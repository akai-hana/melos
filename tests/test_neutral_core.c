/* SPDX-License-Identifier: MPL-2.0 */
/* Compiled against core sources only (no score/effects/adapters). */
#include "mel.h"

#include <math.h>
#include <stdio.h>

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

int main(void) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    mel_runtime *rt = mel_runtime_create(&cfg, NULL, 0);
    CHECK(rt != NULL);
    mel_patch patch;
    mel_patch_init(&patch, 1, MEL_PATCH_TONE);
    CHECK(mel_patch_validate(&patch) == MEL_OK);
    CHECK(mel_runtime_register_patch(rt, &patch) == MEL_OK);
    mel_event event;
    mel_event_init_play(&event, 1, 1.0f, 1.0f, 0, 0, 0, 7, 0);
    CHECK(mel_runtime_post_event(rt, &event) == MEL_OK);
    float stereo[64 * 2];
    CHECK(mel_runtime_render(rt, stereo, 64, 0, 0) == MEL_OK);
    for (int i = 0; i < 128; ++i)
        CHECK(isfinite(stereo[i]) && stereo[i] >= -1.0f && stereo[i] <= 1.0f);
    float dry[4 * 64];
    mel_source_block info[4];
    int sources = mel_runtime_render_buses(rt, stereo, dry, 4, info, 64, 64, 0);
    CHECK(sources >= 0);
    mel_runtime_reset(rt, 1);
    CHECK(mel_runtime_render(rt, NULL, 0, 0, 0) == MEL_OK);
    mel_runtime_stats stats;
    mel_runtime_get_stats(rt, &stats);
    CHECK(stats.active_voices == 0);
    mel_runtime_destroy(rt);
    printf("test_neutral_core: ok\n");
    return 0;
}
