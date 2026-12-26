/* SPDX-License-Identifier: MPL-2.0 */
#include "melos_echeia.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int configure_sound(void *user, melos_runtime *runtime) {
    int *called = (int *)user;
    ++*called;
    melos_patch patch;
    melos_patch_default(&patch);
    patch.id = 1;
    patch.kind = MELOS_PATCH_MODAL;
    patch.base_freq = 330.0f;
    patch.duration_s = 0.3f;
    patch.gain = 0.5f;
    if (melos_runtime_register_patch(runtime, &patch) != MELOS_OK) return -1;
    return 0;
}

static int has_energy(const float *buf, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (fabsf(buf[i]) > 1.0e-6f) return 1;
    return 0;
}

int main(void) {
    melos_echeia_adapter adapter;
    memset(&adapter, 0, sizeof(adapter));
    melos_echeia_config cfg;
    melos_echeia_config_default(&cfg);
    cfg.max_block_frames = 128;
    cfg.preferred_block_frames = 64;
    int configured = 0;
    cfg.user = &configured;
    cfg.configure = configure_sound;
    adapter.config = cfg;

    ech_config echeia_cfg = ech_config_default();
    echeia_cfg.backend = ECH_BACKEND_OFFLINE;
    echeia_cfg.sample_rate = 8000;
    echeia_cfg.buffer_frames = 64;
    ech_renderer renderer = melos_echeia_renderer(&adapter);
    ech *engine = ech_create_with_renderer(&echeia_cfg, &renderer);
    if (!engine || !adapter.runtime || configured != 1) {
        fprintf(stderr, "adapter init failed: %s\n",
                adapter.error[0] ? adapter.error : "unknown");
        return 1;
    }
    const ech_renderer_info *info = ech_renderer_info_get(engine);
    if (!info || info->max_block_frames != 128 || info->caps != 0) {
        fprintf(stderr, "adapter advertised wrong renderer info\n");
        return 1;
    }

    /* Legacy PCM calls must be rejected and never enter the adapter. */
    ech_pcm pcm;
    memset(&pcm, 0, sizeof(pcm));
    float dummy_sample = 0.0f;
    pcm.samples = &dummy_sample;
    pcm.frame_count = 1;
    pcm.sample_rate = 8000;
    pcm.channels = 1;
    ech_play_desc desc = ech_play_desc_default();
    desc.pcm = &pcm;
    if (ech_play(engine, &desc, 0) != 0) {
        fprintf(stderr, "legacy play was not rejected for caps=0 renderer\n");
        return 1;
    }
    if (ech_stop(engine, 1) != ECH_ERR_UNSUPPORTED) {
        fprintf(stderr, "legacy stop was not rejected\n");
        return 1;
    }

    melos_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MELOS_EVENT_PLAY;
    ev.patch_id = 1;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    if (melos_echeia_send(engine, &ev) != ECH_OK) {
        fprintf(stderr, "event send failed\n");
        return 1;
    }

    float out[128 * 2];
    if (ech_offline_render(engine, out, 128, 1000000000ull) != ECH_OK) {
        fprintf(stderr, "offline render failed: %s\n",
                adapter.error[0] ? adapter.error : "unknown");
        return 1;
    }
    if (!has_energy(out, 256)) {
        fprintf(stderr, "Melos adapter produced silence\n");
        return 1;
    }
    for (size_t i = 0; i < 256; ++i) {
        if (!isfinite(out[i]) || out[i] < -1.0f || out[i] > 1.0f) {
            fprintf(stderr, "adapter output out of range\n");
            return 1;
        }
    }

    /* Timestamped events survive a zero-frame drain call. */
    melos_event later;
    memset(&later, 0, sizeof(later));
    later.type = MELOS_EVENT_PLAY;
    later.patch_id = 1;
    later.velocity = 1.0f;
    later.pitch = 1.5f;
    later.timestamp_ns = 1200000000ull;
    if (melos_echeia_send(engine, &later) != ECH_OK) return 1;
    float dummy[2] = {0};
    if (ech_offline_render(engine, dummy, 0, 1000000000ull) != ECH_OK) return 1;
    if (ech_offline_render(engine, out, 64, 2000000000ull) != ECH_OK) return 1;
    if (!has_energy(out, 128)) {
        fprintf(stderr, "future event did not render\n");
        return 1;
    }

    /* Runtime controls remain reachable while active. */
    melos_runtime *rt = melos_echeia_runtime(&adapter);
    if (!rt) {
        fprintf(stderr, "runtime accessor returned NULL\n");
        return 1;
    }
    melos_runtime_set_control(rt, MELOS_CONTROL_INTENSITY, 0.5f);

    ech_destroy(engine);
    if (adapter.runtime != NULL) {
        fprintf(stderr, "adapter runtime was not destroyed\n");
        return 1;
    }
    printf("melos Echeia adapter tests passed\n");
    return 0;
}
