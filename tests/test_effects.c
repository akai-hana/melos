/* SPDX-License-Identifier: MPL-2.0 */
#include "mel.h"
#include "mel_effects.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

static void gen_const(void *user, float *state, float age_s, float dt,
                      float sample_rate, float pitch, float velocity,
                      float *out_l, float *out_r) {
    (void)user; (void)state; (void)age_s; (void)dt; (void)sample_rate;
    (void)pitch; (void)velocity;
    *out_l = 1.0f;
    *out_r = 1.0f;
}

static void gen_sine(void *user, float *state, float age_s, float dt,
                     float sample_rate, float pitch, float velocity,
                     float *out_l, float *out_r) {
    (void)user; (void)velocity;
    const float phase = age_s * 220.0f * pitch;
    *out_l = sinf(6.2831853f * phase) * 0.4f;
    *out_r = cosf(6.2831853f * phase) * 0.4f;
    (void)state; (void)dt; (void)sample_rate;
}

static int setup_runtime(mel_runtime **out, mel_patch *patch_out,
                         mel_generator_fn fn) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.master_gain = 0.5f;
    mel_runtime *rt = mel_runtime_create(&cfg, NULL, 0);
    if (!rt) return 0;
    mel_patch p;
    mel_patch_init(&p, 1, MEL_PATCH_CUSTOM);
    p.gain = 0.5f;
    p.duration_s = 10.0f;
    p.attack_s = 0.0f;
    p.decay = 0.01f;
    p.params.custom.generator = fn;
    if (mel_runtime_register_patch(rt, &p) != MEL_OK) {
        mel_runtime_destroy(rt);
        return 0;
    }
    *out = rt;
    if (patch_out) *patch_out = p;
    return 1;
}

static int test_defaults_validation_and_bypass(void) {
    mel_effects_config cfg;
    mel_effects_config_default(&cfg);
    CHECK(cfg.delay_mix == 0.0f && cfg.chorus_mix == 0.0f &&
          cfg.drive == 1.0f && cfg.compressor_threshold == 0.0f &&
          cfg.duck_depth == 0.0f);
    CHECK(cfg.delay_time_s == 0.18f && cfg.delay_feedback == 0.25f &&
          cfg.chorus_depth_s == 0.0f && cfg.compressor_ratio == 4.0f &&
          cfg.duck_release_s == 0.16f);
    mel_effects_config_default(NULL);

    char err[128];
    CHECK(mel_effects_create(MEL_SAMPLE_RATE_MIN - 1u, err, sizeof(err)) ==
          NULL);
    CHECK(strcmp(err, "mel: invalid config: sample_rate") == 0);
    CHECK(mel_effects_create(MEL_SAMPLE_RATE_MAX + 1u, err, sizeof(err)) ==
          NULL);
    mel_effects *fx = mel_effects_create(48000, err, sizeof(err));
    CHECK(fx != NULL && err[0] == '\0');
    CHECK(mel_effects_configure(fx, NULL) == MEL_ERR_INVALID);
    CHECK(mel_effects_configure(NULL, &cfg) == MEL_ERR_INVALID);
    mel_runtime *rt = NULL;
    CHECK(setup_runtime(&rt, NULL, gen_const));
    CHECK(mel_effects_attach(fx, NULL) == MEL_ERR_INVALID);
    CHECK(mel_effects_attach(NULL, rt) == MEL_ERR_INVALID);
    mel_effects *wrong_rate = mel_effects_create(8000, NULL, 0);
    CHECK(wrong_rate != NULL);
    CHECK(mel_effects_attach(wrong_rate, rt) == MEL_ERR_INVALID);
    mel_effects_destroy(wrong_rate);

    mel_effects_config bad;
    memset(&bad, 0, sizeof(bad));
    bad.delay_time_s = -1.0f;
    bad.delay_feedback = 5.0f;
    bad.delay_mix = 2.0f;
    bad.chorus_depth_s = NAN;
    bad.chorus_mix = 9.0f;
    bad.drive = -3.0f;
    bad.compressor_threshold = -2.0f;
    bad.compressor_ratio = 100.0f;
    bad.duck_depth = 3.0f;
    bad.duck_release_s = -1.0f;
    CHECK(mel_effects_configure(fx, &bad) == MEL_OK);
    /* Restore neutral bypass config. */
    mel_effects_config_default(&cfg);
    CHECK(mel_effects_configure(fx, &cfg) == MEL_OK);
    CHECK(mel_effects_attach(fx, rt) == MEL_OK);

    float a[128 * 2], b[128 * 2];
    mel_event ev;
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, a, 128, 0, 0) == MEL_OK);
    mel_runtime_reset(rt, 0);
    mel_runtime_set_post_process(rt, NULL, NULL);
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, b, 128, 0, 0) == MEL_OK);
    CHECK(memcmp(a, b, sizeof(a)) == 0);

    mel_effects_detach(fx);
    mel_effects_detach(fx);
    mel_effects_detach(NULL);
    mel_effects_destroy(fx);
    mel_effects_destroy(NULL);
    mel_runtime_destroy(rt);
    return 0;
}

static int test_stages_and_sanitization(void) {
    mel_runtime *rt = NULL;
    CHECK(setup_runtime(&rt, NULL, gen_const));
    mel_effects *fx = mel_effects_create(48000, NULL, 0);
    CHECK(fx != NULL);
    mel_effects_config cfg;
    mel_effects_config_default(&cfg);
    cfg.delay_time_s = 0.01f;
    cfg.delay_feedback = 0.5f;
    cfg.delay_mix = 1.0f;
    cfg.chorus_depth_s = 0.004f;
    cfg.chorus_mix = 0.5f;
    cfg.drive = 2.0f;
    cfg.compressor_threshold = 0.1f;
    cfg.compressor_ratio = 8.0f;
    cfg.duck_depth = 1.0f;
    cfg.duck_release_s = 0.01f;
    CHECK(mel_effects_configure(fx, &cfg) == MEL_OK);
    CHECK(mel_effects_attach(fx, rt) == MEL_OK);

    float out[9600 * 2];
    mel_event ev;
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 9600, 0, 0) == MEL_OK);
    int tail_nonzero = 0;
    for (int i = 0; i < 9600 * 2; ++i) {
        CHECK(isfinite(out[i]));
        CHECK(out[i] >= -1.0f && out[i] <= 1.0f);
    }
    for (int i = 7000 * 2; i < 9600 * 2; ++i)
        if (fabsf(out[i]) > 1e-6f) tail_nonzero = 1;
    CHECK(tail_nonzero);

    /* Duck attenuates and then releases. */
    mel_runtime_reset(rt, 0);
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    float before[64 * 2], during[64 * 2], released[64 * 2];
    CHECK(mel_runtime_render(rt, before, 64, 0, 0) == MEL_OK);
    CHECK(mel_runtime_render(rt, before, 64, 64, 0) == MEL_OK);
    mel_effects_duck(fx, 1.0f, 0.01f);
    CHECK(mel_runtime_render(rt, during, 64, 128, 0) == MEL_OK);
    float energy_before = 0.0f, energy_during = 0.0f;
    for (int i = 0; i < 128; ++i) {
        energy_before += fabsf(before[i]);
        energy_during += fabsf(during[i]);
    }
    CHECK(energy_during < energy_before);
    for (uint32_t b = 0; b < 100; ++b)
        CHECK(mel_runtime_render(rt, released, 64, 192 + b * 64, 0) == MEL_OK);
    for (int i = 0; i < 128; ++i) CHECK(isfinite(released[i]));

    /* A custom post-processor can replace the effects callback; detach of the
     * old effects object must not clear the replacement. */
    mel_effects_detach(fx);
    mel_effects_destroy(fx);

    /* Bad generator output still gets sanitized with all effects active. */
    mel_runtime *rt2 = NULL;
    CHECK(setup_runtime(&rt2, NULL, gen_sine));
    fx = mel_effects_create(48000, NULL, 0);
    CHECK(fx != NULL);
    mel_effects_config_default(&cfg);
    cfg.chorus_depth_s = 0.02f; cfg.chorus_mix = 1.0f;
    cfg.delay_time_s = 1.0f; cfg.delay_feedback = 0.95f; cfg.delay_mix = 1.0f;
    cfg.drive = 8.0f; cfg.compressor_threshold = 0.01f;
    cfg.compressor_ratio = 20.0f; cfg.duck_depth = 1.0f;
    CHECK(mel_effects_configure(fx, &cfg) == MEL_OK);
    CHECK(mel_effects_attach(fx, rt2) == MEL_OK);
    float big[4800 * 2];
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt2, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt2, big, 4800, 0, 0) == MEL_OK);
    for (int i = 0; i < 9600; ++i) {
        CHECK(isfinite(big[i]));
        CHECK(big[i] >= -1.0f && big[i] <= 1.0f);
    }
    mel_effects_destroy(fx);
    mel_runtime_destroy(rt2);
    mel_runtime_destroy(rt);
    return 0;
}

static int test_block_partition_effects(void) {
    mel_effects_config cfg;
    mel_effects_config_default(&cfg);
    cfg.delay_time_s = 0.013f; cfg.delay_feedback = 0.4f; cfg.delay_mix = 0.35f;
    cfg.chorus_depth_s = 0.003f; cfg.chorus_mix = 0.3f;
    cfg.drive = 1.7f; cfg.compressor_threshold = 0.2f;
    cfg.compressor_ratio = 4.0f; cfg.duck_depth = 0.5f;
    cfg.duck_release_s = 0.02f;
    mel_runtime *rts[2];
    mel_effects *fx[2];
    for (int r = 0; r < 2; ++r) {
        CHECK(setup_runtime(&rts[r], NULL, gen_sine));
        fx[r] = mel_effects_create(48000, NULL, 0);
        CHECK(fx[r] != NULL);
        CHECK(mel_effects_configure(fx[r], &cfg) == MEL_OK);
        CHECK(mel_effects_attach(fx[r], rts[r]) == MEL_OK);
        mel_event ev;
        mel_event_init_play(&ev, 1, 0.7f, 1.0f, 0, 0, 0, 42, 0);
        CHECK(mel_runtime_post_event(rts[r], &ev) == MEL_OK);
    }
    float whole[1024 * 2], chunks[1024 * 2];
    CHECK(mel_runtime_render(rts[0], whole, 1024, 0, 0) == MEL_OK);
    for (uint32_t pos = 0; pos < 1024; pos += 64) {
        CHECK(mel_runtime_render(rts[1], chunks + pos * 2u, 64, pos, 0) ==
              MEL_OK);
    }
    CHECK(memcmp(whole, chunks, sizeof(whole)) == 0);
    mel_effects_destroy(fx[0]);
    mel_effects_destroy(fx[1]);
    mel_runtime_destroy(rts[0]);
    mel_runtime_destroy(rts[1]);
    return 0;
}


static float block_energy(const float *buf, int count) {
    float energy = 0.0f;
    for (int i = 0; i < count; ++i) energy += fabsf(buf[i]);
    return energy;
}

static int test_duck_requests_and_high_rate_chorus(void) {
    const float requested[] = {-1.0f, 1.0e-9f, 0.0f, NAN};
    for (size_t c = 0; c < sizeof(requested) / sizeof(requested[0]); ++c) {
        mel_runtime *rt = NULL;
        CHECK(setup_runtime(&rt, NULL, gen_const));
        mel_effects *fx = mel_effects_create(48000, NULL, 0);
        CHECK(fx != NULL);
        mel_effects_config cfg;
        mel_effects_config_default(&cfg);
        cfg.duck_depth = 1.0f;
        cfg.duck_release_s = 0.05f;
        CHECK(mel_effects_configure(fx, &cfg) == MEL_OK);
        CHECK(mel_effects_attach(fx, rt) == MEL_OK);
        mel_event ev;
        mel_event_init(&ev, 1);
        CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
        float baseline[64 * 2], during[64 * 2];
        CHECK(mel_runtime_render(rt, baseline, 64, 0, 0) == MEL_OK);
        mel_effects_duck(fx, 1.0f, requested[c]);
        CHECK(mel_runtime_render(rt, during, 64, 64, 0) == MEL_OK);
        CHECK(block_energy(during, 128) <
              block_energy(baseline, 128) * 0.5f);
        for (int i = 0; i < 128; ++i) CHECK(isfinite(during[i]));
        mel_effects_destroy(fx);
        mel_runtime_destroy(rt);
    }

    /* Maximum chorus depth at the maximum supported rate stays in bounds. */
    mel_runtime_config rcfg;
    mel_runtime_config_default(&rcfg);
    rcfg.sample_rate = MEL_SAMPLE_RATE_MAX;
    mel_runtime *rt = mel_runtime_create(&rcfg, NULL, 0);
    CHECK(rt != NULL);
    mel_patch p;
    mel_patch_init(&p, 1, MEL_PATCH_CUSTOM);
    p.gain = 0.4f;
    p.duration_s = 1.0f;
    p.attack_s = 0.0f;
    p.decay = 0.01f;
    p.params.custom.generator = gen_sine;
    CHECK(mel_runtime_register_patch(rt, &p) == MEL_OK);
    mel_effects *fx = mel_effects_create(MEL_SAMPLE_RATE_MAX, NULL, 0);
    CHECK(fx != NULL);
    mel_effects_config cfg;
    mel_effects_config_default(&cfg);
    cfg.chorus_depth_s = 0.02f;
    cfg.chorus_mix = 1.0f;
    cfg.delay_time_s = 0.5f;
    cfg.delay_mix = 0.5f;
    CHECK(mel_effects_configure(fx, &cfg) == MEL_OK);
    CHECK(mel_effects_attach(fx, rt) == MEL_OK);
    mel_event ev;
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    float out[512 * 2];
    CHECK(mel_runtime_render(rt, out, 512, 0, 0) == MEL_OK);
    for (int i = 0; i < 1024; ++i) {
        CHECK(isfinite(out[i]));
        CHECK(out[i] >= -1.0f && out[i] <= 1.0f);
    }
    mel_effects_destroy(fx);
    mel_runtime_destroy(rt);
    return 0;
}

typedef struct replace_ctx { int calls; } replace_ctx;
static void replace_post(void *user, float *stereo, uint32_t frames,
                         uint32_t sample_rate, uint64_t frame_index) {
    replace_ctx *ctx = (replace_ctx *)user;
    (void)stereo; (void)frames; (void)sample_rate; (void)frame_index;
    ctx->calls++;
}

static int test_replacement_and_destroy_order(void) {
    mel_runtime *rt = NULL;
    CHECK(setup_runtime(&rt, NULL, gen_const));
    mel_effects *fx = mel_effects_create(48000, NULL, 0);
    CHECK(fx != NULL);
    CHECK(mel_effects_attach(fx, rt) == MEL_OK);
    replace_ctx rc = {0};
    mel_runtime_set_post_process(rt, replace_post, &rc);
    mel_effects_detach(fx);
    float out[32 * 2];
    mel_event ev;
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 32, 0, 0) == MEL_OK);
    CHECK(rc.calls == 1);
    mel_effects_destroy(fx);
    mel_runtime_destroy(rt);
    return 0;
}

int main(void) {
    if (test_defaults_validation_and_bypass()) return 1;
    if (test_stages_and_sanitization()) return 1;
    if (test_block_partition_effects()) return 1;
    if (test_duck_requests_and_high_rate_chorus()) return 1;
    if (test_replacement_and_destroy_order()) return 1;
    printf("test_effects: ok\n");
    return 0;
}
