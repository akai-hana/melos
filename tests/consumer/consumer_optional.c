/* SPDX-License-Identifier: MPL-2.0 */
#include "mel.h"
#include "mel_effects.h"
#include "mel_score.h"
#ifdef MEL_CONSUMER_WITH_ECHEIA
#include "mel_echeia.h"
#endif

#include <math.h>
#include <stdio.h>
#include <string.h>

int main(void) {
#ifdef MEL_CONSUMER_EXPECT_CAPACITY
    if (MEL_MAX_VOICES != 8u || MEL_MAX_STEPS != 16u) {
        fprintf(stderr, "consumer: exported capacity macros not propagated\n");
        return 1;
    }
#endif
    mel_limits limits;
    mel_get_limits(&limits);
#ifdef MEL_CONSUMER_EXPECT_CAPACITY
    if (limits.max_voices != 8u || limits.max_steps != 16u) {
        fprintf(stderr, "consumer: linked capacity mismatch\n");
        return 1;
    }
#endif

    mel_runtime_config config;
    mel_runtime_config_default(&config);
    config.sample_rate = 48000;
    char err[128];
    mel_runtime *rt = mel_runtime_create(&config, err, sizeof(err));
    if (!rt) {
        fprintf(stderr, "consumer: create failed: %s\n", err);
        return 1;
    }

    mel_patch patch;
    mel_patch_init(&patch, 1, MEL_PATCH_TONE);
    patch.duration_s = 0.1f;
    if (mel_runtime_register_patch(rt, &patch) != MEL_OK) {
        mel_runtime_destroy(rt);
        return 1;
    }

    mel_score_track track;
    memset(&track, 0, sizeof(track));
    track.pattern_a_steps = 4;
    track.pattern_a[0].patch_id = 1;
    mel_score_config score;
    mel_score_config_default(&score);
    score.tracks = &track;
    score.track_count = 1;
    if (mel_score_attach(rt, &score) != MEL_OK) {
        mel_runtime_destroy(rt);
        return 1;
    }

    mel_effects *effects = mel_effects_create(48000, err, sizeof(err));
    if (!effects) {
        fprintf(stderr, "consumer: effects create failed: %s\n", err);
        mel_runtime_destroy(rt);
        return 1;
    }
    mel_effects_config fx;
    mel_effects_config_default(&fx);
    if (mel_effects_configure(effects, &fx) != MEL_OK ||
        mel_effects_attach(effects, rt) != MEL_OK) {
        mel_effects_destroy(effects);
        mel_runtime_destroy(rt);
        return 1;
    }

#ifdef MEL_CONSUMER_WITH_ECHEIA
    mel_echeia_adapter adapter;
    memset(&adapter, 0, sizeof(adapter));
    mel_echeia_config_default(&adapter.config);
    if (!adapter.config.name || strcmp(adapter.config.name, "mel") != 0 ||
        adapter.config.runtime.sample_rate != 0) {
        fprintf(stderr, "consumer: echeia defaults invalid\n");
        mel_effects_destroy(effects);
        mel_runtime_destroy(rt);
        return 1;
    }
#endif

    float block[128 * 2];
    for (int i = 0; i < 4; ++i) {
        if (mel_runtime_render(rt, block, 128, (uint64_t)i * 128,
                               (uint64_t)i * 128 * 1000000000ull / 48000ull) != MEL_OK) {
            mel_effects_destroy(effects);
            mel_runtime_destroy(rt);
            return 1;
        }
        for (int s = 0; s < 256; ++s) {
            if (!isfinite(block[s]) || block[s] < -1.0f || block[s] > 1.0f) {
                fprintf(stderr, "consumer: unsanitized output\n");
                mel_effects_destroy(effects);
                mel_runtime_destroy(rt);
                return 1;
            }
        }
    }

    mel_effects_destroy(effects);
    mel_runtime_destroy(rt);
    puts("optional consumer: ok");
    return 0;
}
