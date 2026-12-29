/* SPDX-License-Identifier: MPL-2.0 */
#include "mel.h"
#include "test_helpers.h"
#include "test_mel_common.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct post_ctx {
    int calls;
    uint32_t frames;
    uint64_t frame_index;
} post_ctx;

void post_scale(void *user, float *stereo, uint32_t frames,
                       uint32_t sample_rate, uint64_t frame_index) {
    post_ctx *ctx = (post_ctx *)user;
    ctx->calls++;
    ctx->frames = frames;
    ctx->frame_index = frame_index;
    if (sample_rate != 48000u) return;
    for (uint32_t i = 0; i < frames * 2u; ++i) stereo[i] *= 0.5f;
}

void post_destroy(void *user, float *stereo, uint32_t frames,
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

int test_voices_stealing_diagnostics(void) {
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

int test_generators_samples_and_split(void) {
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

int test_post_process_and_rates(void) {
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

int test_patch_seed_and_split_steal(void) {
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
