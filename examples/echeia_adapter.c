/* SPDX-License-Identifier: MPL-2.0 */
/* Optional Echeia adapter example. Build with -DMEL_ENABLE_ECHEIA=ON and an
 * Echeia checkout in MEL_ECHEIA_DIR. Uses Echeia's offline backend. */
#include "mel_echeia.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int configure_sound(void *user, mel_runtime *runtime) {
    (void)user;
    mel_patch patch;
    mel_patch_init(&patch, 1u, MEL_PATCH_MODAL);
    patch.base_freq = 330.0f;
    patch.duration_s = 0.25f;
    patch.gain = 0.3f;
    return mel_runtime_register_patch(runtime, &patch) == MEL_OK ? 0 : -1;
}

int main(void) {
    mel_echeia_adapter adapter;
    memset(&adapter, 0, sizeof(adapter));
    mel_echeia_config_default(&adapter.config);
    adapter.config.max_block_frames = 256u;
    adapter.config.preferred_block_frames = 128u;
    adapter.config.configure = configure_sound;

    ech_config engine_config = ech_config_default();
    engine_config.backend = ECH_BACKEND_OFFLINE;
    engine_config.sample_rate = 48000u;
    engine_config.buffer_frames = 128u;

    ech_renderer renderer = mel_echeia_renderer(&adapter);
    ech *engine = ech_create_with_renderer(&engine_config, &renderer);
    if (!engine) {
        const char *error = mel_echeia_error(&adapter);
        fprintf(stderr, "engine creation failed: %s\n",
                error ? error : "unknown");
        return 1;
    }

    mel_event event;
    mel_event_init_play(&event, 1u, 1.0f, 1.0f, 0, 0u, 0u, 5u, 0u);
    if (mel_echeia_send(engine, &event) != ECH_OK) {
        fprintf(stderr, "event send failed\n");
        ech_destroy(engine);
        return 1;
    }

    float out[128u * 2u];
    if (ech_offline_render(engine, out, 128u, 1000000000ull) != ECH_OK) {
        const char *error = mel_echeia_error(&adapter);
        fprintf(stderr, "render failed: %s\n", error ? error : "unknown");
        ech_destroy(engine);
        return 1;
    }
    double energy = 0.0;
    for (uint32_t i = 0; i < 128u * 2u; ++i) {
        if (!isfinite(out[i]) || out[i] < -1.0f || out[i] > 1.0f) {
            fprintf(stderr, "adapter output out of range\n");
            ech_destroy(engine);
            return 1;
        }
        energy += fabs((double)out[i]);
    }
    printf("rendered 128 frames through Echeia; abs-sum %.4f\n", energy);
    ech_destroy(engine);
    return 0;
}
