/* SPDX-License-Identifier: MPL-2.0 */
#include "mel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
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

static void gen_stereo(void *user, float *state, float age_s, float dt,
                       float sample_rate, float pitch, float velocity,
                       float *out_l, float *out_r) {
    (void)user; (void)state; (void)age_s; (void)dt; (void)sample_rate;
    (void)pitch; (void)velocity;
    *out_l = 1.0f;
    *out_r = -1.0f;
}

static void gen_bad(void *user, float *state, float age_s, float dt,
                    float sample_rate, float pitch, float velocity,
                    float *out_l, float *out_r) {
    (void)user; (void)state; (void)age_s; (void)dt; (void)sample_rate;
    (void)pitch; (void)velocity;
    *out_l = NAN;
    *out_r = INFINITY;
}

static void gen_huge(void *user, float *state, float age_s, float dt,
                     float sample_rate, float pitch, float velocity,
                     float *out_l, float *out_r) {
    (void)user; (void)state; (void)age_s; (void)dt; (void)sample_rate;
    (void)pitch; (void)velocity;
    *out_l = 1.0e30f;
    *out_r = -1.0e30f;
}

static void gen_state(void *user, float *state, float age_s, float dt,
                      float sample_rate, float pitch, float velocity,
                      float *out_l, float *out_r) {
    (void)user; (void)age_s; (void)dt; (void)sample_rate; (void)pitch;
    (void)velocity;
    state[0] += 1.0f;
    *out_l = state[0] * 0.01f;
    *out_r = -state[0] * 0.01f;
}

static int register_custom(mel_runtime *rt, uint32_t id, uint32_t flags) {
    mel_patch p;
    mel_patch_init(&p, id, MEL_PATCH_CUSTOM);
    p.duration_s = 2.0f;
    p.gain = 0.5f;
    p.decay = 0.01f;
    p.attack_s = 0.0f;
    p.flags = flags;
    p.params.custom.generator = gen_const;
    return mel_runtime_register_patch(rt, &p);
}

static int register_kind(mel_runtime *rt, uint32_t id, uint32_t kind,
                         mel_generator_fn fn) {
    mel_patch p;
    mel_patch_init(&p, id, kind);
    p.duration_s = 0.4f;
    if (kind == MEL_PATCH_SAMPLE) p.params.sample.sample_id = 7u;
    if (kind == MEL_PATCH_CUSTOM) p.params.custom.generator = fn;
    return mel_runtime_register_patch(rt, &p);
}

static int test_config_errors_limits(void) {
    mel_limits limits;
    mel_get_limits(&limits);
    CHECK(limits.abi_version == MEL_ABI_VERSION);
    CHECK(limits.max_voices == MEL_MAX_VOICES);
    CHECK(limits.max_patches == MEL_MAX_PATCHES);
    CHECK(limits.max_samples == MEL_MAX_SAMPLES);
    CHECK(limits.max_partials == MEL_MAX_PARTIALS);
    CHECK(limits.max_steps == MEL_MAX_STEPS);
    CHECK(limits.max_tracks == MEL_MAX_TRACKS);
    CHECK(limits.generator_state_size == MEL_GENERATOR_STATE_SIZE);
    CHECK(limits.event_queue_capacity == MEL_EVENT_QUEUE_CAPACITY);
    CHECK(limits.pending_events == MEL_PENDING_EVENTS);
    CHECK(limits.drain_budget == MEL_DRAIN_BUDGET);
    CHECK(limits.sample_rate_min == MEL_SAMPLE_RATE_MIN);
    CHECK(limits.sample_rate_max == MEL_SAMPLE_RATE_MAX);
    CHECK(limits.default_block_frames == MEL_DEFAULT_BLOCK_FRAMES);
    CHECK(limits.bus_count == MEL_BUS_COUNT);
    CHECK(limits.control_count == MEL_CONTROL_COUNT);
    mel_get_limits(NULL);

    CHECK(strcmp(mel_result_message(MEL_OK), "ok") == 0);
    CHECK(mel_result_message(MEL_ERR_INVALID) != NULL);
    CHECK(mel_result_message(MEL_ERR_FULL) != NULL);
    CHECK(mel_result_message(MEL_ERR_UNSUPPORTED) != NULL);

    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    CHECK(cfg.max_voices == ((MEL_MAX_VOICES < MEL_DEFAULT_MAX_VOICES)
                             ? MEL_MAX_VOICES : MEL_DEFAULT_MAX_VOICES));
    CHECK(cfg.sample_rate == MEL_DEFAULT_SAMPLE_RATE);
    CHECK(cfg.master_gain == 1.0f);
    mel_runtime_config_default(NULL);

    char err[128];
    mel_runtime *rt = mel_runtime_create(NULL, err, sizeof(err));
    CHECK(rt != NULL);
    CHECK(err[0] == '\0');
    CHECK(mel_runtime_sample_rate(rt) == MEL_DEFAULT_SAMPLE_RATE);
    CHECK(mel_runtime_max_voices(rt) == cfg.max_voices);
    CHECK(mel_runtime_sample_rate(NULL) == 0);
    CHECK(mel_runtime_max_voices(NULL) == 0);
    mel_runtime_destroy(rt);
    mel_runtime_destroy(NULL);

    cfg.sample_rate = 0;
    rt = mel_runtime_create(&cfg, err, sizeof(err));
    CHECK(rt != NULL);
    CHECK(mel_runtime_sample_rate(rt) == 48000u);
    mel_runtime_destroy(rt);

    cfg.sample_rate = MEL_SAMPLE_RATE_MIN;
    rt = mel_runtime_create(&cfg, err, sizeof(err));
    CHECK(rt != NULL && mel_runtime_sample_rate(rt) == MEL_SAMPLE_RATE_MIN);
    mel_runtime_destroy(rt);
    cfg.sample_rate = MEL_SAMPLE_RATE_MAX;
    rt = mel_runtime_create(&cfg, err, sizeof(err));
    CHECK(rt != NULL && mel_runtime_sample_rate(rt) == MEL_SAMPLE_RATE_MAX);
    mel_runtime_destroy(rt);

    cfg.sample_rate = MEL_SAMPLE_RATE_MIN - 1u;
    CHECK(mel_runtime_create(&cfg, err, sizeof(err)) == NULL);
    CHECK(strcmp(err, "mel: invalid config: sample_rate") == 0);
    cfg.sample_rate = MEL_SAMPLE_RATE_MAX + 1u;
    CHECK(mel_runtime_create(&cfg, err, sizeof(err)) == NULL);
    CHECK(strcmp(err, "mel: invalid config: sample_rate") == 0);

    mel_runtime_config_default(&cfg);
    cfg.max_voices = MEL_MAX_VOICES + 1u;
    CHECK(mel_runtime_create(&cfg, err, sizeof(err)) == NULL);
    CHECK(strcmp(err, "mel: invalid config: max_voices") == 0);
    cfg.max_voices = MEL_MAX_VOICES;
    rt = mel_runtime_create(&cfg, err, sizeof(err));
    CHECK(rt != NULL && mel_runtime_max_voices(rt) == MEL_MAX_VOICES);
    mel_runtime_destroy(rt);
    cfg.max_voices = 1;
    rt = mel_runtime_create(&cfg, err, sizeof(err));
    CHECK(rt != NULL && mel_runtime_max_voices(rt) == 1u);
    mel_runtime_destroy(rt);
    cfg.max_voices = 0;
    rt = mel_runtime_create(&cfg, err, sizeof(err));
    {
        const uint32_t expected = MEL_MAX_VOICES < MEL_DEFAULT_MAX_VOICES
            ? MEL_MAX_VOICES : MEL_DEFAULT_MAX_VOICES;
        CHECK(rt != NULL && mel_runtime_max_voices(rt) == expected);
    }
    mel_runtime_destroy(rt);

    mel_runtime_config_default(&cfg);
    cfg.master_gain = 0.0f;
    rt = mel_runtime_create(&cfg, err, sizeof(err));
    CHECK(rt != NULL);
    mel_runtime_destroy(rt);
    cfg.master_gain = 8.0f;
    rt = mel_runtime_create(&cfg, err, sizeof(err));
    CHECK(rt != NULL);
    mel_runtime_destroy(rt);
    cfg.master_gain = -0.1f;
    CHECK(mel_runtime_create(&cfg, err, sizeof(err)) == NULL);
    CHECK(strcmp(err, "mel: invalid config: master_gain") == 0);
    cfg.master_gain = 8.1f;
    CHECK(mel_runtime_create(&cfg, err, sizeof(err)) == NULL);
    cfg.master_gain = NAN;
    CHECK(mel_runtime_create(&cfg, err, sizeof(err)) == NULL);
    CHECK(strcmp(err, "mel: invalid config: master_gain") == 0);

    mel_runtime_config_default(&cfg);
    cfg.control_smoothing_s = -1.0f;
    CHECK(mel_runtime_create(&cfg, err, sizeof(err)) == NULL);
    CHECK(strcmp(err, "mel: invalid config: control_smoothing_s") == 0);
    cfg.control_smoothing_s = INFINITY;
    CHECK(mel_runtime_create(&cfg, err, sizeof(err)) == NULL);
    cfg.control_smoothing_s = 0.0f;
    rt = mel_runtime_create(&cfg, err, sizeof(err));
    CHECK(rt != NULL);
    mel_runtime_destroy(rt);
    return 0;
}

static int test_patch_validation(void) {
    mel_patch p;
    mel_patch_init(&p, 1, MEL_PATCH_MODAL);
    CHECK(mel_patch_validate(&p) == MEL_OK);
    mel_patch_init(&p, 1, MEL_PATCH_TRANSIENT);
    CHECK(mel_patch_validate(&p) == MEL_OK);
    mel_patch_init(&p, 1, MEL_PATCH_FM);
    CHECK(mel_patch_validate(&p) == MEL_OK);
    mel_patch_init(&p, 1, MEL_PATCH_TONE);
    CHECK(mel_patch_validate(&p) == MEL_OK);
    mel_patch_init(&p, 1, MEL_PATCH_NOISE);
    CHECK(mel_patch_validate(&p) == MEL_OK);
    mel_patch_init(&p, 1, MEL_PATCH_SAMPLE);
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    p.params.sample.sample_id = 1;
    CHECK(mel_patch_validate(&p) == MEL_OK);
    mel_patch_init(&p, 1, MEL_PATCH_CUSTOM);
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    p.params.custom.generator = gen_const;
    CHECK(mel_patch_validate(&p) == MEL_OK);
    p.params.custom.state[0] = NAN;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    CHECK(mel_patch_validate(NULL) == MEL_ERR_INVALID);

    mel_patch_init(&p, 0, MEL_PATCH_MODAL);
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    p.id = 1;
    p.kind = 99;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    mel_patch_init(&p, 1, MEL_PATCH_MODAL);
    p.flags = 2u;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    p.flags = MEL_PATCH_FLAG_SPATIAL;
    CHECK(mel_patch_validate(&p) == MEL_OK);
    p.base_freq = 0.0f;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    p.base_freq = 440.0f;
    p.duration_s = 31.0f;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    p.duration_s = 0.5f;
    p.gain = 5.0f;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    p.gain = 0.5f;
    p.brightness = 1.1f;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    p.brightness = 0.5f;
    p.decay = 300.0f;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    p.decay = 6.0f;
    p.attack_s = 3.0f;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    p.attack_s = 0.0f;
    p.params.modal.partial_count = 0;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    p.params.modal.partial_count = MEL_MAX_PARTIALS;
    p.params.modal.stretch = NAN;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    mel_patch_init(&p, 1, MEL_PATCH_FM);
    p.params.fm.index = -1.0f;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    mel_patch_init(&p, 1, MEL_PATCH_TRANSIENT);
    p.params.transient.sweep = 2.0f;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    mel_patch_init(NULL, 1, MEL_PATCH_MODAL);

    CHECK(register_kind(NULL, 1, MEL_PATCH_MODAL, NULL) == MEL_ERR_INVALID);
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    mel_runtime *rt = mel_runtime_create(&cfg, NULL, 0);
    CHECK(rt != NULL);
    CHECK(mel_runtime_register_patch(rt, NULL) == MEL_ERR_INVALID);
    mel_patch bad;
    mel_patch_init(&bad, 0, MEL_PATCH_MODAL);
    CHECK(mel_runtime_register_patch(rt, &bad) == MEL_ERR_INVALID);
    for (uint32_t i = 0; i < MEL_MAX_PATCHES; ++i)
        CHECK(register_kind(rt, i + 1u, MEL_PATCH_TONE, NULL) == MEL_OK);
    mel_patch_init(&bad, 1, MEL_PATCH_FM);
    CHECK(mel_runtime_register_patch(rt, &bad) == MEL_OK);
    mel_patch_init(&bad, MEL_MAX_PATCHES + 1u, MEL_PATCH_TONE);
    CHECK(mel_runtime_register_patch(rt, &bad) == MEL_ERR_FULL);
    mel_runtime_destroy(rt);

    float samples[4] = {0.1f, 0.2f, 0.3f, 0.4f};
    mel_sample s;
    memset(&s, 0, sizeof(s));
    s.id = 1; s.samples = samples; s.frames = 4; s.channels = 1;
    s.sample_rate = 48000; s.loop = 1; s.loop_end = 0;
    rt = mel_runtime_create(&cfg, NULL, 0);
    CHECK(mel_runtime_register_sample(NULL, &s) == MEL_ERR_INVALID);
    CHECK(mel_runtime_register_sample(rt, NULL) == MEL_ERR_INVALID);
    CHECK(mel_runtime_register_sample(rt, &s) == MEL_OK);
    s.id = 0;
    CHECK(mel_runtime_register_sample(rt, &s) == MEL_ERR_INVALID);
    s.id = 2; s.samples = NULL;
    CHECK(mel_runtime_register_sample(rt, &s) == MEL_ERR_INVALID);
    s.samples = samples; s.frames = 0;
    CHECK(mel_runtime_register_sample(rt, &s) == MEL_ERR_INVALID);
    s.frames = 4; s.channels = 3;
    CHECK(mel_runtime_register_sample(rt, &s) == MEL_ERR_INVALID);
    s.channels = 1; s.sample_rate = 7999;
    CHECK(mel_runtime_register_sample(rt, &s) == MEL_ERR_INVALID);
    s.sample_rate = 192001;
    CHECK(mel_runtime_register_sample(rt, &s) == MEL_ERR_INVALID);
    for (uint32_t i = 0; i < MEL_MAX_SAMPLES; ++i) {
        s.id = i + 1u; s.sample_rate = 48000; s.channels = 1; s.frames = 4;
        CHECK(mel_runtime_register_sample(rt, &s) == MEL_OK);
    }
    s.id = MEL_MAX_SAMPLES + 10u;
    CHECK(mel_runtime_register_sample(rt, &s) == MEL_ERR_FULL);
    s.id = 1;
    CHECK(mel_runtime_register_sample(rt, &s) == MEL_OK);
    mel_runtime_destroy(rt);
    return 0;
}

static int test_event_validation(void) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    mel_runtime *rt = mel_runtime_create(&cfg, NULL, 0);
    CHECK(rt != NULL);
    CHECK(register_custom(rt, 1, 0) == MEL_OK);

    mel_event ev;
    mel_event_init(&ev, 1);
    CHECK(ev.type == MEL_EVENT_PLAY && ev.bus == 0);
    CHECK(ev.velocity == 1.0f && ev.pitch == 1.0f);
    CHECK(ev.decay_scale == 1.0f && ev.gain_scale == 1.0f);
    mel_event_init_play(&ev, 1, 0.5f, 2.0f, 7, 1, MEL_EVENT_FLAG_SPATIAL,
                        99, 12345);
    CHECK(ev.velocity == 0.5f && ev.pitch == 2.0f && ev.priority == 7);
    CHECK(ev.bus == 1 && ev.flags == MEL_EVENT_FLAG_SPATIAL &&
          ev.seed == 99 && ev.timestamp_ns == 12345);
    mel_event_set_modulation(&ev, 5.0f, -2.0f, 0.0f);
    CHECK(ev.brightness_delta == 1.0f && ev.decay_scale == 1.0f &&
          ev.gain_scale == 0.0f);
    mel_event_set_modulation(&ev, NAN, 2.0f, 3.0f);
    CHECK(ev.brightness_delta == 0.0f && ev.decay_scale == 2.0f &&
          ev.gain_scale == 3.0f);
    mel_event_set_modulation(&ev, 0.0f, 1.0f, NAN);
    CHECK(ev.gain_scale == 1.0f);
    mel_event_init(NULL, 1);
    mel_event_init_play(NULL, 1, 1, 1, 0, 0, 0, 0, 0);
    mel_event_set_modulation(NULL, 0, 1, 1);

    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(NULL, &ev) == MEL_ERR_INVALID);
    CHECK(mel_runtime_post_event(rt, NULL) == MEL_ERR_INVALID);
    ev.type = 2;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_ERR_INVALID);
    mel_event_init(&ev, 999);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_ERR_INVALID);
    mel_event_init(&ev, 1);
    ev.bus = MEL_BUS_COUNT;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_ERR_INVALID);
    ev.bus = 0;
    ev.flags = 0x10u;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_ERR_INVALID);
    mel_runtime_stats st;
    mel_runtime_get_stats(rt, &st);
    CHECK(st.dropped_events == 0 && st.dropped_voices == 0);
    CHECK(mel_runtime_play(rt, 1, 1, 1, 0, 0, 0, 0, 0) == MEL_OK);
    CHECK(mel_runtime_play(rt, 1, 1, 1, 0, 9, 0, 0, 0) == MEL_ERR_INVALID);
    CHECK(mel_runtime_play(NULL, 1, 1, 1, 0, 0, 0, 0, 0) == MEL_ERR_INVALID);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.dropped_events == 0);
    mel_runtime_destroy(rt);
    return 0;
}

static int test_master_gain_and_controls(void) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.master_gain = 0.0f;
    cfg.control_smoothing_s = 0.0005f;
    mel_runtime *rt = mel_runtime_create(&cfg, NULL, 0);
    CHECK(rt != NULL);
    CHECK(register_custom(rt, 1, 0) == MEL_OK);
    mel_event ev;
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    float out[128 * 2];
    CHECK(mel_runtime_render(rt, out, 128, 0, 0) == MEL_OK);
    for (int i = 0; i < 256; ++i) CHECK(out[i] == 0.0f);

    mel_runtime_set_control(rt, MEL_CONTROL_MASTER_GAIN, 1.0f);
    CHECK(mel_runtime_get_control(rt, MEL_CONTROL_MASTER_GAIN) == 1.0f);
    for (uint32_t block = 0; block < 20; ++block)
        CHECK(mel_runtime_render(rt, out, 128, 128 * (block + 1), 0) == MEL_OK);
    CHECK(out[0] > 0.05f);
    CHECK(out[0] <= 1.0f);

    mel_runtime_set_control(rt, MEL_CONTROL_MASTER_GAIN, NAN);
    CHECK(mel_runtime_get_control(rt, MEL_CONTROL_MASTER_GAIN) == 0.0f);
    mel_runtime_set_control(rt, MEL_CONTROL_MASTER_GAIN, 99.0f);
    CHECK(mel_runtime_get_control(rt, MEL_CONTROL_MASTER_GAIN) == 8.0f);
    mel_runtime_set_control(rt, MEL_CONTROL_MASTER_GAIN, -5.0f);
    CHECK(mel_runtime_get_control(rt, MEL_CONTROL_MASTER_GAIN) == 0.0f);

    for (uint32_t c = 1; c < MEL_CONTROL_COUNT; ++c) {
        CHECK(mel_runtime_get_control(rt, c) == 0.0f);
        mel_runtime_set_control(rt, c, 2.5f);
        CHECK(mel_runtime_get_control(rt, c) == 1.0f);
        mel_runtime_set_control(rt, c, -2.5f);
        CHECK(mel_runtime_get_control(rt, c) == 0.0f);
    }
    mel_runtime_set_control(rt, 99, 1.0f);
    CHECK(mel_runtime_get_control(rt, 99) == 0.0f);
    CHECK(mel_runtime_get_control(NULL, 0) == 0.0f);
    mel_runtime_destroy(rt);

    mel_runtime_config_default(&cfg);
    cfg.control_smoothing_s = 0.05f;
    rt = mel_runtime_create(&cfg, NULL, 0);
    CHECK(register_custom(rt, 1, 0) == MEL_OK);
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    mel_runtime_set_control(rt, MEL_CONTROL_MASTER_GAIN, 0.0f);
    CHECK(mel_runtime_render(rt, out, 64, 0, 0) == MEL_OK);
    CHECK(out[2] > 0.3f && out[2] < 0.6f);
    for (uint32_t b = 1; b < 200; ++b)
        CHECK(mel_runtime_render(rt, out, 64, b * 64, 0) == MEL_OK);
    CHECK(fabsf(out[0]) < 0.1f);
    mel_runtime_destroy(rt);
    return 0;
}

static int test_voices_stealing_diagnostics(void) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.max_voices = 2;
    mel_runtime *rt = mel_runtime_create(&cfg, NULL, 0);
    CHECK(rt != NULL);
    CHECK(register_custom(rt, 1, 0) == MEL_OK);
    CHECK(register_custom(rt, 2, 0) == MEL_OK);
    CHECK(register_custom(rt, 3, 0) == MEL_OK);
    CHECK(mel_runtime_play(rt, 1, 1, 1, 0, 0, 0, 0, 0) == MEL_OK);
    CHECK(mel_runtime_play(rt, 2, 1, 1, 5, 0, 0, 0, 0) == MEL_OK);
    CHECK(mel_runtime_play(rt, 3, 1, 1, 10, 0, 0, 0, 0) == MEL_OK);
    float out[64 * 2];
    CHECK(mel_runtime_render(rt, out, 64, 0, 0) == MEL_OK);
    mel_runtime_stats st;
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 2);
    CHECK(st.dropped_voices == 0);
    mel_voice_info info;
    CHECK(mel_runtime_get_voice_info(rt, 0, &info) == MEL_OK);
    CHECK(info.active == 1 && info.patch_id == 3 && info.bus == 0);
    CHECK(mel_runtime_get_voice_info(rt, 1, &info) == MEL_OK);
    CHECK(info.active == 1 && info.patch_id == 2);
    CHECK(info.level > 0.0f);
    CHECK(mel_runtime_current_voice_level(rt, 1) == info.level);
    CHECK(mel_runtime_get_voice_info(rt, 2, &info) == MEL_ERR_INVALID);
    CHECK(mel_runtime_get_voice_info(rt, 0, NULL) == MEL_ERR_INVALID);
    CHECK(mel_runtime_current_voice_level(rt, 2) == 0.0f);
    CHECK(mel_runtime_current_voice_level(rt, 999) == 0.0f);

    CHECK(mel_runtime_play(rt, 1, 1, 1, -1, 0, 0, 0, 0) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 16, 64, 0) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.dropped_voices == 1);

    /* High-priority flag adds a deterministic boost and can steal. */
    CHECK(mel_runtime_play(rt, 1, 1, 1, 0, 0, MEL_EVENT_FLAG_HIGH_PRIORITY,
                           0, 0) == MEL_OK);
    CHECK(mel_runtime_play(rt, 1, 1, 1, 1, 0, MEL_EVENT_FLAG_HIGH_PRIORITY,
                           0, 0) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 16, 80, 0) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.dropped_voices == 1);
    /* Bus and spatial metadata are reflected in diagnostics. */
    mel_runtime *rt2 = mel_runtime_create(&cfg, NULL, 0);
    CHECK(rt2 != NULL);
    CHECK(register_custom(rt2, 4, 0) == MEL_OK);
    CHECK(mel_runtime_play(rt2, 4, 1, 1, 0, 1, MEL_EVENT_FLAG_SPATIAL,
                           0, 0) == MEL_OK);
    CHECK(mel_runtime_render(rt2, out, 32, 0, 0) == MEL_OK);
    CHECK(mel_runtime_get_voice_info(rt2, 0, &info) == MEL_OK);
    CHECK(info.active && info.bus == 1 &&
          info.flags == MEL_EVENT_FLAG_SPATIAL);
    mel_runtime_destroy(rt2);
    mel_runtime_destroy(rt);
    return 0;
}

static int test_timing_events(void) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.max_voices = 8;
    mel_runtime *rt = mel_runtime_create(&cfg, NULL, 0);
    CHECK(rt != NULL);
    CHECK(register_custom(rt, 1, 0) == MEL_OK);
    float out[512 * 2];
    const uint64_t anchor = 1000000000ull;

    mel_event ev;
    mel_event_init_play(&ev, 1, 1.0f, 1.0f, 0, 0, 0, 1,
                        anchor + 1000000ull); /* 1 ms = 48 samples */
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, NULL, 0, 0, anchor) == MEL_OK);
    mel_runtime_stats st;
    mel_runtime_get_stats(rt, &st);
    CHECK(st.pending_events == 1);
    CHECK(st.rendered_frames == 0);
    for (uint32_t b = 0; b < 6; ++b) {
        CHECK(mel_runtime_render(rt, out, 8, b * 8, anchor) == MEL_OK);
        mel_runtime_get_stats(rt, &st);
        CHECK(st.active_voices == 0);
    }
    CHECK(mel_runtime_render(rt, out, 8, 48, anchor) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 1);
    CHECK(st.rendered_frames == 56);
    mel_runtime_reset(rt, 0);
    CHECK(mel_runtime_render(rt, NULL, 0, 64, anchor) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 0);

    /* Late event is applied at the block start. */
    mel_event_init_play(&ev, 1, 1, 1, 0, 0, 0, 2, anchor - 5000ull);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 16, 100, anchor) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 1);

    /* Timestamp 0 is immediate regardless of anchor. */
    mel_runtime_reset(rt, 0);
    mel_event_init_play(&ev, 1, 1, 1, 0, 0, 0, 3, 0);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 16, 100, anchor) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 1);

    /* anchor 0 treats non-zero timestamps as due now. */
    mel_runtime_reset(rt, 0);
    mel_event_init_play(&ev, 1, 1, 1, 0, 0, 0, 4, UINT64_MAX);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 16, 100, 0) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 1);

    /* Zero-frame call drains but does not apply until a rendered frame. */
    mel_runtime_reset(rt, 0);
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, NULL, 0, 100, 0) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.pending_events == 1 && st.active_voices == 0);
    CHECK(mel_runtime_render(rt, out, 1, 100, 0) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.pending_events == 0 && st.active_voices == 1);

    /* Pause discards queued events; resume does not replay them. */
    mel_runtime_reset(rt, 0);
    mel_runtime_set_paused(rt, 1);
    CHECK(mel_runtime_is_paused(rt));
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 32, 200, 0) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 0);
    mel_runtime_set_paused(rt, 0);
    CHECK(!mel_runtime_is_paused(rt));
    CHECK(mel_runtime_render(rt, out, 32, 232, 0) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 0);

    /* Reset discards pending future events and stale queued events. */
    mel_event_init_play(&ev, 1, 1, 1, 0, 0, 0, 5, UINT64_MAX);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, NULL, 0, 300, anchor) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.pending_events == 1);
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    mel_runtime_reset(rt, 77); /* queued event is now stale generation */
    CHECK(mel_runtime_render(rt, out, 16, 300, anchor) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.pending_events == 0 && st.active_voices == 0);

    /* Queue full accounting. */
    mel_runtime_reset(rt, 0);
    CHECK(mel_runtime_render(rt, NULL, 0, 400, 0) == MEL_OK);
    mel_event_init(&ev, 1);
    for (uint32_t i = 0; i < MEL_EVENT_QUEUE_CAPACITY; ++i)
        CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_ERR_FULL);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.dropped_events == 1);

    /* Drain budget and pending capacity. */
    mel_runtime_destroy(rt);
    rt = mel_runtime_create(&cfg, NULL, 0);
    CHECK(register_custom(rt, 1, 0) == MEL_OK);
    const uint32_t future_count = MEL_PENDING_EVENTS + 32u;
    for (uint32_t i = 0; i < future_count; ++i) {
        mel_event_init_play(&ev, 1, 1, 1, 0, 0, 0, i + 1, UINT64_MAX);
        CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
        if ((i + 1u) % (MEL_DRAIN_BUDGET / 2u) == 0u)
            CHECK(mel_runtime_render(rt, NULL, 0, 0, anchor) == MEL_OK);
    }
    for (uint32_t i = 0; i < 8; ++i)
        CHECK(mel_runtime_render(rt, NULL, 0, 0, anchor) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.pending_events <= MEL_PENDING_EVENTS);
    CHECK(st.dropped_future_events > 0);
    mel_runtime_destroy(rt);
    return 0;
}

static int test_generators_samples_and_split(void) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.max_voices = 4;
    cfg.master_gain = 0.25f;
    mel_runtime *rt = mel_runtime_create(&cfg, NULL, 0);
    CHECK(rt != NULL);
    CHECK(register_custom(rt, 1, 0) == MEL_OK);

    /* Custom generator stereo and state. */
    mel_patch sp;
    mel_patch_init(&sp, 2, MEL_PATCH_CUSTOM);
    sp.gain = 0.2f;
    sp.duration_s = 2.0f;
    sp.attack_s = 0.0f;
    sp.decay = 0.01f;
    sp.params.custom.generator = gen_stereo;
    CHECK(mel_runtime_register_patch(rt, &sp) == MEL_OK);
    float out[64 * 2];
    mel_event ev;
    mel_event_init(&ev, 2);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 64, 0, 0) == MEL_OK);
    CHECK(out[2] > 0.0f && out[3] < 0.0f);
    CHECK(fabsf(out[2] + out[3]) < 1e-7f);

    mel_patch badp;
    mel_patch_init(&badp, 3, MEL_PATCH_CUSTOM);
    badp.params.custom.generator = gen_bad;
    CHECK(mel_runtime_register_patch(rt, &badp) == MEL_OK);
    mel_runtime_reset(rt, 0);
    mel_event_init(&ev, 3);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 64, 0, 0) == MEL_OK);
    for (int i = 0; i < 128; ++i)
        CHECK(isfinite(out[i]) && out[i] >= -1.0f && out[i] <= 1.0f);

    mel_patch huge;
    mel_patch_init(&huge, 4, MEL_PATCH_CUSTOM);
    huge.params.custom.generator = gen_huge;
    CHECK(mel_runtime_register_patch(rt, &huge) == MEL_OK);
    mel_runtime_reset(rt, 0);
    mel_event_init(&ev, 4);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 64, 0, 0) == MEL_OK);
    for (int i = 0; i < 128; ++i)
        CHECK(isfinite(out[i]) && out[i] >= -1.0f && out[i] <= 1.0f);

    /* Deterministic stateful custom generator across runs. */
    mel_patch stp;
    mel_patch_init(&stp, 5, MEL_PATCH_CUSTOM);
    stp.gain = 0.1f;
    stp.duration_s = 1.0f;
    stp.attack_s = 0.0f;
    stp.decay = 0.01f;
    stp.params.custom.generator = gen_state;
    stp.params.custom.state[0] = 0.5f;
    CHECK(mel_runtime_register_patch(rt, &stp) == MEL_OK);
    float a[256 * 2], b[256 * 2];
    mel_runtime *r1 = mel_runtime_create(&cfg, NULL, 0);
    mel_runtime *r2 = mel_runtime_create(&cfg, NULL, 0);
    CHECK(r1 && r2);
    CHECK(mel_runtime_register_patch(r1, &stp) == MEL_OK);
    CHECK(mel_runtime_register_patch(r2, &stp) == MEL_OK);
    mel_event_init(&ev, 5);
    CHECK(mel_runtime_post_event(r1, &ev) == MEL_OK);
    CHECK(mel_runtime_post_event(r2, &ev) == MEL_OK);
    CHECK(mel_runtime_render(r1, a, 256, 0, 0) == MEL_OK);
    CHECK(mel_runtime_render(r2, b, 256, 0, 0) == MEL_OK);
    CHECK(memcmp(a, b, sizeof(a)) == 0);
    mel_runtime_destroy(r1);
    mel_runtime_destroy(r2);

    /* Sample playback, loop, and stereo channels. */
    float sample_data[8] = {0.5f, -0.5f, 0.5f, -0.5f,
                            0.5f, -0.5f, 0.5f, -0.5f};
    mel_sample sample;
    memset(&sample, 0, sizeof(sample));
    sample.id = 7; sample.samples = sample_data; sample.frames = 4;
    sample.channels = 2; sample.sample_rate = 48000; sample.loop = 1;
    sample.loop_start = 0; sample.loop_end = 4;
    CHECK(mel_runtime_register_sample(rt, &sample) == MEL_OK);
    mel_patch samp;
    mel_patch_init(&samp, 6, MEL_PATCH_SAMPLE);
    samp.gain = 1.0f; samp.duration_s = 1.0f; samp.attack_s = 0.0f;
    samp.decay = 0.01f;
    samp.params.sample.sample_id = 7;
    CHECK(mel_runtime_register_patch(rt, &samp) == MEL_OK);
    mel_runtime_reset(rt, 0);
    mel_event_init(&ev, 6);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 64, 0, 0) == MEL_OK);
    int lpos = 0, rpos = 0;
    for (int i = 0; i < 64; ++i) {
        if (out[i * 2] > 0.01f) lpos = 1;
        if (out[i * 2 + 1] < -0.01f) rpos = 1;
    }
    CHECK(lpos && rpos);
    CHECK(fabsf(out[2] - 0.5f * cfg.master_gain) < 0.05f);

    /* Sample playback applies patch gain and event velocity exactly once. */
    samp.gain = 0.5f;
    CHECK(mel_runtime_register_patch(rt, &samp) == MEL_OK);
    mel_runtime_reset(rt, 0);
    mel_event_init(&ev, 6);
    ev.velocity = 0.5f;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 64, 0, 0) == MEL_OK);
    CHECK(fabsf(out[2] - 0.5f * 0.5f * 0.5f * cfg.master_gain) < 0.005f);
    CHECK(fabsf(out[3] + 0.5f * 0.5f * 0.5f * cfg.master_gain) < 0.005f);

    /* Split-output contract: spatial dry mono, non-spatial stereo. */
    mel_runtime_config scfg;
    mel_runtime_config_default(&scfg);
    scfg.master_gain = 1.0f;
    scfg.max_voices = 4;
    mel_runtime *srt = mel_runtime_create(&scfg, NULL, 0);
    CHECK(srt != NULL);
    CHECK(register_custom(srt, 1, MEL_PATCH_FLAG_SPATIAL) == MEL_OK);
    CHECK(register_custom(srt, 2, 0) == MEL_OK);
    mel_event_init(&ev, 1);
    ev.position[0] = 1.0f; ev.position[1] = 2.0f; ev.position[2] = 3.0f;
    ev.bus = 1; ev.flags = MEL_EVENT_FLAG_SPATIAL;
    CHECK(mel_runtime_post_event(srt, &ev) == MEL_OK);
    mel_event_init(&ev, 2);
    CHECK(mel_runtime_post_event(srt, &ev) == MEL_OK);
    float stereo[64 * 2], dry[64 * 2];
    mel_source_block info[2];
    int sources = mel_runtime_render_buses(srt, stereo, dry, 2, info, 64, 0, 0);
    CHECK(sources == 1);
    CHECK(info[0].voice_index == 0 && info[0].patch_id == 1 &&
          info[0].bus == 1 && info[0].flags == MEL_EVENT_FLAG_SPATIAL);
    CHECK(info[0].position[0] == 1.0f && info[0].position[1] == 2.0f &&
          info[0].position[2] == 3.0f && info[0].gain == 1.0f);
    CHECK(info[1].voice_index == 0 && info[1].patch_id == 0);
    CHECK(dry[1] > 0.0f);
    CHECK(stereo[2] > 0.0f); /* non-spatial voice present */
    CHECK(memcmp(dry, stereo, sizeof(dry)) != 0);

    CHECK(mel_runtime_render_buses(srt, NULL, NULL, 0, NULL, 64, 128, 0) ==
          MEL_ERR_INVALID);
    CHECK(mel_runtime_render_buses(srt, stereo, NULL, 1, info, 64, 128, 0) ==
          MEL_ERR_INVALID);
    CHECK(mel_runtime_render_buses(srt, stereo, dry, 1, NULL, 64, 128, 0) ==
          MEL_ERR_INVALID);
    CHECK(mel_runtime_render_buses(NULL, stereo, dry, 1, info, 64, 0, 0) ==
          MEL_ERR_INVALID);
    /* A zero-frame drain must not drop active spatial voices. */
    CHECK(mel_runtime_render_buses(srt, NULL, NULL, 0, NULL, 0, 0, 0) ==
          MEL_OK);
    mel_runtime_stats st;
    mel_runtime_get_stats(srt, &st);
    CHECK(st.dropped_voices == 0);

    /* Zero source slots drops active spatial voices deterministically. */
    mel_runtime_reset(srt, 0);
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(srt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(srt, stereo, 16, 0, 0) == MEL_OK);
    CHECK(mel_runtime_render_buses(srt, stereo, NULL, 0, NULL, 16, 16, 0) ==
          MEL_OK);
    mel_runtime_get_stats(srt, &st);
    CHECK(st.dropped_voices == 1);
    mel_runtime_destroy(srt);
    mel_runtime_destroy(rt);
    return 0;
}

typedef struct post_ctx {
    int calls;
    uint32_t frames;
    uint64_t frame_index;
} post_ctx;

static void post_scale(void *user, float *stereo, uint32_t frames,
                       uint32_t sample_rate, uint64_t frame_index) {
    post_ctx *ctx = (post_ctx *)user;
    ctx->calls++;
    ctx->frames = frames;
    ctx->frame_index = frame_index;
    if (sample_rate != 48000u) return;
    for (uint32_t i = 0; i < frames * 2u; ++i) stereo[i] *= 0.5f;
}

static void post_destroy(void *user, float *stereo, uint32_t frames,
                         uint32_t sample_rate, uint64_t frame_index) {
    post_ctx *ctx = (post_ctx *)user;
    (void)sample_rate;
    ctx->calls++;
    ctx->frames = frames;
    ctx->frame_index = frame_index;
    for (uint32_t i = 0; i < frames; ++i) {
        stereo[i * 2u] = 1.0e30f;
        stereo[i * 2u + 1u] = NAN;
    }
}

static int test_post_process_and_rates(void) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.master_gain = 1.0f;
    mel_runtime *rt = mel_runtime_create(&cfg, NULL, 0);
    CHECK(register_custom(rt, 1, 0) == MEL_OK);
    float base[32 * 2], processed[32 * 2];
    mel_event ev;
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, base, 32, 0, 0) == MEL_OK);
    mel_runtime_reset(rt, 0);
    post_ctx pc = {0};
    mel_runtime_set_post_process(rt, post_scale, &pc);
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, processed, 32, 0, 0) == MEL_OK);
    CHECK(pc.calls == 1 && pc.frames == 32 && pc.frame_index == 0);
    for (int i = 0; i < 64; ++i)
        CHECK(fabsf(processed[i] - base[i] * 0.5f) < 1e-7f);
    mel_runtime_set_post_process(rt, post_destroy, &pc);
    mel_runtime_reset(rt, 0);
    mel_event_init(&ev, 1);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, processed, 32, 64, 0) == MEL_OK);
    CHECK(pc.frame_index == 64);
    for (int i = 0; i < 32; ++i) {
        CHECK(processed[i * 2] == 1.0f);
        CHECK(processed[i * 2 + 1] == 0.0f);
    }
    mel_runtime_set_post_process(rt, NULL, NULL);
    mel_runtime_destroy(rt);

    /* All synthesis kinds render finite bounded output at all supported rates. */
    const uint32_t rates[] = {8000, 48000, 192000};
    const uint32_t kinds[] = {MEL_PATCH_MODAL, MEL_PATCH_TRANSIENT,
                              MEL_PATCH_FM, MEL_PATCH_TONE, MEL_PATCH_NOISE};
    for (size_t r = 0; r < 3; ++r) {
        mel_runtime_config_default(&cfg);
        cfg.sample_rate = rates[r];
        cfg.master_gain = 1.0f;
        rt = mel_runtime_create(&cfg, NULL, 0);
        CHECK(rt != NULL);
        for (uint32_t k = 0; k < 5; ++k) {
            CHECK(register_kind(rt, k + 1u, kinds[k], NULL) == MEL_OK);
            mel_event_init(&ev, k + 1u);
            CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
        }
        float buf[256 * 2];
        CHECK(mel_runtime_render(rt, buf, 256, 0, 0) == MEL_OK);
        int nonzero = 0;
        for (int i = 0; i < 512; ++i) {
            CHECK(isfinite(buf[i]));
            CHECK(buf[i] >= -1.0f && buf[i] <= 1.0f);
            if (fabsf(buf[i]) > 1e-7f) nonzero = 1;
        }
        CHECK(nonzero);
        mel_runtime_destroy(rt);
    }
    return 0;
}


static int test_patch_seed_and_split_steal(void) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.master_gain = 1.0f;

    /* Patch seed is mixed into every voice seed and changes output. */
    float seed_a[64 * 2], seed_b[64 * 2];
    for (int r = 0; r < 2; ++r) {
        mel_runtime *rt = mel_runtime_create(&cfg, NULL, 0);
        CHECK(rt != NULL);
        mel_patch p;
        mel_patch_init(&p, 1, MEL_PATCH_TRANSIENT);
        p.duration_s = 0.5f;
        p.seed = r == 0 ? 11u : 22u;
        CHECK(mel_runtime_register_patch(rt, &p) == MEL_OK);
        mel_event ev;
        mel_event_init_play(&ev, 1, 1.0f, 1.0f, 0, 0, 0, 5u, 0);
        CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
        CHECK(mel_runtime_render(rt, r == 0 ? seed_a : seed_b, 64, 0, 0) ==
              MEL_OK);
        mel_runtime_destroy(rt);
    }
    CHECK(memcmp(seed_a, seed_b, sizeof(seed_a)) != 0);
    int seed_energy = 0;
    for (size_t i = 0; i < 128; ++i)
        if (fabsf(seed_a[i]) > 1e-6f) seed_energy = 1;
    CHECK(seed_energy);

    /* A mid-block spatial steal reuses the voice's old split slot, clearing
     * the prior owner's samples and updating source metadata. */
    cfg.max_voices = 1;
    mel_runtime *rt = mel_runtime_create(&cfg, NULL, 0);
    CHECK(rt != NULL);
    CHECK(register_custom(rt, 1, 0) == MEL_OK);
    CHECK(register_custom(rt, 2, 0) == MEL_OK);
    const uint64_t anchor = 1000000000ull;
    mel_event first, second;
    mel_event_init_play(&first, 1, 1.0f, 1.0f, 0, 0, MEL_EVENT_FLAG_SPATIAL,
                        1u, 0);
    mel_event_init_play(&second, 2, 1.0f, 1.0f, 1, 0, MEL_EVENT_FLAG_SPATIAL,
                        2u, anchor + 333333ull);
    CHECK(mel_runtime_post_event(rt, &first) == MEL_OK);
    CHECK(mel_runtime_post_event(rt, &second) == MEL_OK);
    float stereo[64 * 2], dry[64];
    mel_source_block info[1];
    CHECK(mel_runtime_render_buses(rt, stereo, dry, 1, info, 64, 0, anchor) ==
          1);
    CHECK(info[0].voice_index == 0 && info[0].patch_id == 2);
    for (int i = 0; i < 16; ++i) CHECK(dry[i] == 0.0f);
    int late_dry = 0;
    for (int i = 16; i < 64; ++i)
        if (fabsf(dry[i]) > 1e-5f) late_dry = 1;
    CHECK(late_dry);
    for (int i = 0; i < 128; ++i) CHECK(stereo[i] == 0.0f);

    /* A mid-block non-spatial steal removes the old split slot. */
    mel_runtime_reset(rt, 0);
    mel_event_init_play(&first, 1, 1.0f, 1.0f, 0, 0, MEL_EVENT_FLAG_SPATIAL,
                        3u, 0);
    mel_event_init_play(&second, 2, 1.0f, 1.0f, 10, 0, 0, 4u,
                        anchor + 333333ull);
    CHECK(mel_runtime_post_event(rt, &first) == MEL_OK);
    CHECK(mel_runtime_post_event(rt, &second) == MEL_OK);
    CHECK(mel_runtime_render_buses(rt, stereo, dry, 1, info, 64, 0, anchor) ==
          0);
    for (int i = 0; i < 64; ++i) CHECK(dry[i] == 0.0f);
    CHECK(info[0].voice_index == 0 && info[0].patch_id == 0);
    int late_stereo = 0;
    for (int i = 32 * 2; i < 64 * 2; ++i)
        if (fabsf(stereo[i]) > 1e-5f) late_stereo = 1;
    CHECK(late_stereo);
    mel_runtime_destroy(rt);
    return 0;
}

static int test_determinism_partition(void) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.max_voices = 8;
    cfg.master_gain = 0.8f;
    mel_runtime_config_default(&cfg);
    cfg.max_voices = 8;
    mel_runtime* rts[2];
    const uint32_t kinds[] = {MEL_PATCH_MODAL, MEL_PATCH_TRANSIENT,
                              MEL_PATCH_FM, MEL_PATCH_TONE, MEL_PATCH_NOISE};
    for (int r = 0; r < 2; ++r) {
        rts[r] = mel_runtime_create(&cfg, NULL, 0);
        CHECK(rts[r] != NULL);
        for (uint32_t k = 0; k < 5; ++k)
            CHECK(register_kind(rts[r], k + 1u, kinds[k], NULL) == MEL_OK);
        const uint64_t anchor = 1000000000ull;
        for (uint32_t k = 0; k < 5; ++k) {
            mel_event ev;
            mel_event_init_play(&ev, k + 1u, 0.5f + 0.1f * (float)k,
                                1.0f + 0.1f * (float)k, (int32_t)k, 0, 0,
                                k + 1u, anchor + (uint64_t)k * 250000ull);
            mel_event_set_modulation(&ev, 0.2f, 1.1f, 0.9f);
            CHECK(mel_runtime_post_event(rts[r], &ev) == MEL_OK);
        }
    }
    float whole[512 * 2], chunks[512 * 2];
    const uint64_t anchor = 1000000000ull;
    CHECK(mel_runtime_render(rts[0], whole, 512, 0, anchor) == MEL_OK);
    for (uint32_t pos = 0; pos < 512; pos += 32) {
        CHECK(mel_runtime_render(rts[1], chunks + pos * 2u, 32, pos,
                                 anchor) == MEL_OK);
    }
    CHECK(memcmp(whole, chunks, sizeof(whole)) == 0);
    for (int i = 0; i < 1024; ++i) CHECK(isfinite(whole[i]));
    mel_runtime_destroy(rts[0]);
    mel_runtime_destroy(rts[1]);
    return 0;
}

int main(void) {
    if (test_config_errors_limits()) return 1;
    if (test_patch_validation()) return 1;
    if (test_event_validation()) return 1;
    if (test_master_gain_and_controls()) return 1;
    if (test_voices_stealing_diagnostics()) return 1;
    if (test_timing_events()) return 1;
    if (test_generators_samples_and_split()) return 1;
    if (test_post_process_and_rates()) return 1;
    if (test_patch_seed_and_split_steal()) return 1;
    if (test_determinism_partition()) return 1;
    printf("test_mel: ok\n");
    return 0;
}
