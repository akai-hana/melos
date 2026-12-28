/* SPDX-License-Identifier: MPL-2.0 */
#include "mel_echeia.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int teardown_calls = 0;

static void teardown_sound(void *user, mel_runtime *runtime) {
    int *called = (int *)user;
    if (called && runtime && mel_runtime_sample_rate(runtime) == 8000u)
        *called += 100;
    ++teardown_calls;
}

static int fail_configure(void *user, mel_runtime *runtime) {
    int *called = (int *)user;
    (void)runtime;
    ++*called;
    return -1;
}

static int configure_sound(void *user, mel_runtime *runtime) {
    int *called = (int *)user;
    ++*called;
    mel_patch patch;
    mel_patch_init(&patch, 1, MEL_PATCH_MODAL);
    patch.base_freq = 330.0f;
    patch.duration_s = 0.3f;
    patch.gain = 0.5f;
    if (mel_runtime_register_patch(runtime, &patch) != MEL_OK) return -1;
    return 0;
}

static int has_energy(const float *buf, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (fabsf(buf[i]) > 1.0e-6f) return 1;
    return 0;
}

int main(void) {
    mel_echeia_adapter adapter;
    memset(&adapter, 0, sizeof(adapter));
    mel_echeia_config cfg;
    mel_echeia_config_default(&cfg);
    if (cfg.runtime.sample_rate != 0u) {
        fprintf(stderr, "config default did not adopt engine rate mode\n");
        return 1;
    }
    cfg.max_block_frames = 128;
    cfg.preferred_block_frames = 64;
    int configured = 0;
    cfg.user = &configured;
    cfg.configure = configure_sound;
    cfg.teardown = teardown_sound;
    adapter.config = cfg;

    ech_config echeia_cfg = ech_config_default();
    echeia_cfg.backend = ECH_BACKEND_OFFLINE;
    echeia_cfg.sample_rate = 8000;
    echeia_cfg.buffer_frames = 64;
    ech_renderer renderer = mel_echeia_renderer(&adapter);
    ech *engine = ech_create_with_renderer(&echeia_cfg, &renderer);
    if (!engine || !adapter.runtime || configured != 1) {
        fprintf(stderr, "adapter init failed: %s\n",
                adapter.error[0] ? adapter.error : "unknown");
        return 1;
    }
    if (mel_runtime_sample_rate(adapter.runtime) != 8000u) {
        fprintf(stderr, "adapter did not adopt engine sample rate\n");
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

    mel_event ev;
    mel_event_init_play(&ev, 1, 1.0f, 1.0f, 0, 0, 0, 0, 0);
    if (mel_echeia_send(engine, &ev) != ECH_OK) {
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
    mel_event later;
    mel_event_init_play(&later, 1, 1.0f, 1.5f, 0, 0, 0, 0, 1200000000ull);
    if (mel_echeia_send(engine, &later) != ECH_OK) return 1;
    float dummy[2] = {0};
    if (ech_offline_render(engine, dummy, 0, 1000000000ull) != ECH_OK) return 1;
    if (ech_offline_render(engine, out, 64, 2000000000ull) != ECH_OK) return 1;
    if (!has_energy(out, 128)) {
        fprintf(stderr, "future event did not render\n");
        return 1;
    }

    /* Runtime controls and master gain remain reachable while active. */
    mel_runtime *rt = mel_echeia_runtime(&adapter);
    if (!rt) {
        fprintf(stderr, "runtime accessor returned NULL\n");
        return 1;
    }
    mel_runtime_set_control(rt, MEL_CONTROL_MASTER_GAIN, 0.5f);
    mel_runtime_set_control(rt, 1, 0.5f);
    if (mel_runtime_get_control(rt, 1) != 0.5f) return 1;

    ech_destroy(engine);
    if (adapter.runtime != NULL) {
        fprintf(stderr, "adapter runtime was not destroyed\n");
        return 1;
    }
    if (teardown_calls != 1 || configured != 101) {
        fprintf(stderr, "adapter teardown was not called correctly\n");
        return 1;
    }

    /* A non-zero runtime rate must match the engine's renderer rate. */
    mel_echeia_adapter bad;
    memset(&bad, 0, sizeof(bad));
    mel_echeia_config_default(&bad.config);
    bad.config.runtime.sample_rate = 48000;
    ech_renderer bad_renderer = mel_echeia_renderer(&bad);
    ech *bad_engine = ech_create_with_renderer(&echeia_cfg, &bad_renderer);
    if (bad_engine != NULL || bad.runtime != NULL ||
        bad.error[0] == '\0') {
        if (bad_engine) ech_destroy(bad_engine);
        fprintf(stderr, "mismatched sample rate was not rejected\n");
        return 1;
    }
    /* Configure failure tears down the runtime and latches an error. */
    teardown_calls = 0;
    mel_echeia_adapter failed;
    memset(&failed, 0, sizeof(failed));
    mel_echeia_config_default(&failed.config);
    int failed_configured = 0;
    failed.config.user = &failed_configured;
    failed.config.configure = fail_configure;
    failed.config.teardown = teardown_sound;
    ech_renderer failed_renderer = mel_echeia_renderer(&failed);
    ech *failed_engine =
        ech_create_with_renderer(&echeia_cfg, &failed_renderer);
    if (failed_engine != NULL || failed.runtime != NULL ||
        failed_configured != 101 || teardown_calls != 1 ||
        mel_echeia_error(&failed) == NULL) {
        if (failed_engine) ech_destroy(failed_engine);
        fprintf(stderr, "configure failure teardown/error path failed\n");
        return 1;
    }
    printf("test_mel_echeia: ok\n");
    return 0;
}
