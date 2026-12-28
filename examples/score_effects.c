/* SPDX-License-Identifier: MPL-2.0 */
/* Optional-module example using explicit score patterns and bypass-default
 * effects configured with a light delay. */
#include "mel.h"
#include "mel_effects.h"
#include "mel_score.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    mel_runtime_config config;
    mel_runtime_config_default(&config);
    config.sample_rate = 48000u;
    config.master_gain = 0.7f;
    char err[128];
    mel_runtime *rt = mel_runtime_create(&config, err, sizeof(err));
    if (!rt) {
        fprintf(stderr, "create failed: %s\n", err);
        return 1;
    }

    mel_patch patch;
    mel_patch_init(&patch, 1u, MEL_PATCH_TONE);
    patch.base_freq = 220.0f;
    patch.duration_s = 0.3f;
    patch.gain = 0.25f;
    if (mel_runtime_register_patch(rt, &patch) != MEL_OK) {
        mel_runtime_destroy(rt);
        return 1;
    }

    mel_score_track track;
    memset(&track, 0, sizeof(track));
    track.pattern_a_steps = 8u;
    for (uint32_t i = 0; i < 8u; i += 2u) {
        track.pattern_a[i].patch_id = 1u;
        track.pattern_a[i].velocity = 0.8f;
        track.pattern_a[i].pitch = (i == 2u) ? 1.5f : 1.0f;
        track.pattern_a[i].decay_scale = 1.0f;
        track.pattern_a[i].gain_scale = 1.0f;
    }
    mel_score_config score;
    mel_score_config_default(&score);
    score.bpm = 132.0f;
    score.tracks = &track;
    score.track_count = 1u;
    if (mel_score_attach(rt, &score) != MEL_OK) {
        mel_runtime_destroy(rt);
        return 1;
    }

    mel_effects *effects = mel_effects_create(48000u, err, sizeof(err));
    if (!effects) {
        fprintf(stderr, "effects create failed: %s\n", err);
        mel_runtime_destroy(rt);
        return 1;
    }
    mel_effects_config fxcfg;
    mel_effects_config_default(&fxcfg);
    fxcfg.delay_time_s = 0.14f;
    fxcfg.delay_feedback = 0.3f;
    fxcfg.delay_mix = 0.25f;
    if (mel_effects_configure(effects, &fxcfg) != MEL_OK ||
        mel_effects_attach(effects, rt) != MEL_OK) {
        mel_effects_destroy(effects);
        mel_runtime_destroy(rt);
        return 1;
    }

    float block[128u * 2u];
    double energy = 0.0;
    uint64_t frame_index = 0;
    for (int i = 0; i < 80; ++i) {
        const uint64_t anchor_ns =
            frame_index * 1000000000ull / config.sample_rate;
        if (mel_runtime_render(rt, block, 128u, frame_index, anchor_ns) !=
            MEL_OK) {
            mel_effects_destroy(effects);
            mel_runtime_destroy(rt);
            return 1;
        }
        for (uint32_t s = 0; s < 128u * 2u; ++s)
            energy += fabs((double)block[s]);
        frame_index += 128u;
    }
    mel_runtime_stats stats;
    mel_runtime_get_stats(rt, &stats);
    printf("score steps %llu; frames %llu; abs-sum %.4f\n",
           (unsigned long long)stats.score_steps,
           (unsigned long long)stats.rendered_frames, energy);
    mel_effects_destroy(effects);
    mel_runtime_destroy(rt);
    return 0;
}
