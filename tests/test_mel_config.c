/* SPDX-License-Identifier: MPL-2.0 */
#include "mel.h"
#include "test_gen_const.h"
#include "test_helpers.h"
#include "test_mel_common.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int test_config_errors_limits(void) {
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

int test_patch_validation(void) {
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

int test_event_validation(void) {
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

int test_master_gain_and_controls(void) {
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
