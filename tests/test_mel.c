/* SPDX-License-Identifier: MPL-2.0 */
#include "mel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        failures++; \
    } \
} while (0)

static void add_patch(mel_runtime *rt, uint32_t id, uint32_t kind,
                      uint32_t flags, float freq, float dur, float gain) {
    mel_patch p;
    mel_patch_default(&p);
    p.id = id;
    p.kind = kind;
    p.flags = flags;
    p.base_freq = freq;
    p.duration_s = dur;
    p.gain = gain;
    p.attack_s = 0.0001f;
    p.decay = 3.0f;
    p.brightness = 0.7f;
    p.partial_count = 3;
    p.index = kind == MEL_PATCH_FM ? 0.8f : 0.0f;
    CHECK(mel_runtime_register_patch(rt, &p) == MEL_OK);
}

static int all_zero(const float *buf, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (buf[i] != 0.0f) return 0;
    }
    return 1;
}

static int all_finite_bounded(const float *buf, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (!isfinite(buf[i]) || buf[i] < -1.0001f || buf[i] > 1.0001f) return 0;
    }
    return 1;
}

static void test_config_validation(void) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    CHECK(cfg.max_voices == 32);
    CHECK(cfg.sample_rate == 48000);
    CHECK(cfg.max_music_voices == 0);
    char err[64] = {0};
    CHECK(mel_runtime_create(NULL, 7999, err, sizeof(err)) == NULL);
    CHECK(err[0] != 0);
    CHECK(mel_runtime_create(NULL, 192001, NULL, 0) == NULL);
    mel_runtime *rt = mel_runtime_create(NULL, 8000, NULL, 0);
    CHECK(rt != NULL);
    CHECK(mel_runtime_sample_rate(rt) == 8000);
    CHECK(mel_runtime_max_voices(rt) == 32);
    mel_runtime_destroy(rt);
    rt = mel_runtime_create(&cfg, 0, NULL, 0);
    CHECK(rt != NULL);
    CHECK(mel_runtime_sample_rate(rt) == 48000);
    mel_runtime_destroy(rt);
    mel_runtime_destroy(NULL);
}

static void test_dsp_stability(void) {
    static const uint32_t rates[] = {8000, 48000, 192000};
    static const uint32_t kinds[] = {
        MEL_PATCH_MODAL, MEL_PATCH_IMPACT, MEL_PATCH_FM,
        MEL_PATCH_TONE, MEL_PATCH_NOISE
    };
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
        mel_runtime_config cfg;
        mel_runtime_config_default(&cfg);
        cfg.max_voices = 16;
        mel_runtime *rt = mel_runtime_create(&cfg, rates[r], NULL, 0);
        CHECK(rt != NULL);
        if (!rt) continue;
        for (uint32_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
            add_patch(rt, k + 1, kinds[k], 0, 180.0f + 40.0f * (float)k,
                      0.02f, 0.4f);
            float vel = 1.0f;
            float pitch = 1.0f + 0.1f * (float)k;
            float params[4] = {0.0f, 1.0f, 1.0f, 0.0f};
            mel_event ev;
            memset(&ev, 0, sizeof(ev));
            ev.type = MEL_EVENT_PLAY;
            ev.patch_id = k + 1;
            ev.seed = 100u + k;
            ev.velocity = vel;
            ev.pitch = pitch;
            ev.priority = 10;
            memcpy(ev.params, params, sizeof(params));
            CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
        }
        float out[1024 * 2];
        uint64_t frame = 0;
        int nonzero = 0;
        for (int block = 0; block < 8; ++block) {
            CHECK(mel_runtime_render(rt, out, 128, frame,
                                       (uint64_t)((double)frame * 1e9 / rates[r]),
                                       1.0f) == MEL_OK);
            CHECK(all_finite_bounded(out, 256));
            if (!all_zero(out, 256)) nonzero = 1;
            frame += 128;
        }
        CHECK(nonzero);
        mel_runtime_stats st;
        mel_runtime_get_stats(rt, &st);
        CHECK(st.rendered_frames == 1024);
        CHECK(st.active_voices <= 16);
        mel_runtime_destroy(rt);
    }
}

static void setup_deterministic_runtime(mel_runtime *rt) {
    add_patch(rt, 1, MEL_PATCH_TONE, MEL_PATCH_FLAG_MUSIC, 55.0f, 0.2f, 0.35f);
    add_patch(rt, 2, MEL_PATCH_MODAL, MEL_PATCH_FLAG_MUSIC, 220.0f, 0.2f, 0.35f);
    add_patch(rt, 3, MEL_PATCH_TONE, MEL_PATCH_FLAG_MUSIC, 110.0f, 0.3f, 0.25f);
    add_patch(rt, 4, MEL_PATCH_NOISE, 0, 300.0f, 0.12f, 0.45f);
    mel_layer_config layers[4];
    memset(layers, 0, sizeof(layers));
    layers[0].patch_id = 1; layers[0].role = MEL_LAYER_BASS;
    layers[0].step_mask = 0x5555; layers[0].steps = 16;
    layers[0].gain = 0.5f; layers[0].base_freq = 55.0f;
    layers[1].patch_id = 2; layers[1].role = MEL_LAYER_ARP;
    layers[1].step_mask = 0xffff; layers[1].steps = 16;
    layers[1].gain = 0.35f; layers[1].base_freq = 220.0f;
    layers[1].min_energy = 0.2f;
    layers[2].patch_id = 3; layers[2].role = MEL_LAYER_PAD;
    layers[2].step_mask = 0x1111; layers[2].steps = 16;
    layers[2].gain = 0.25f; layers[2].base_freq = 110.0f;
    layers[3].patch_id = 4; layers[3].role = MEL_LAYER_PERC;
    layers[3].step_mask = 0xaaaa; layers[3].steps = 16;
    layers[3].gain = 0.4f; layers[3].base_freq = 300.0f;
    CHECK(mel_runtime_configure_score(rt, 150.0f, 4, 4, layers, 4) == MEL_OK);
    mel_effects_config fx;
    mel_effects_config_default(&fx);
    fx.delay_time_s = 0.07f;
    fx.delay_feedback = 0.3f;
    fx.delay_mix = 0.35f;
    fx.chorus_depth_s = 0.004f;
    fx.chorus_mix = 0.3f;
    fx.drive = 1.7f;
    CHECK(mel_runtime_configure_effects(rt, &fx) == MEL_OK);
    mel_runtime_set_control(rt, MEL_CONTROL_ENERGY, 0.8f);
    mel_runtime_set_control(rt, MEL_CONTROL_MOD_3, 0.6f);
    mel_runtime_set_control(rt, MEL_CONTROL_MOD_2, 0.5f);
    mel_runtime_set_control(rt, MEL_CONTROL_MOD_1, 0.3f);
}

static void test_determinism_and_block_partition(void) {
    const uint32_t rate = 16000;
    const uint32_t frames = 4096;
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.max_voices = 32;
    cfg.seed = 123456u;
    mel_runtime *a = mel_runtime_create(&cfg, rate, NULL, 0);
    mel_runtime *b = mel_runtime_create(&cfg, rate, NULL, 0);
    mel_runtime *c = mel_runtime_create(&cfg, rate, NULL, 0);
    CHECK(a && b && c);
    if (!a || !b || !c) return;
    setup_deterministic_runtime(a);
    setup_deterministic_runtime(b);
    setup_deterministic_runtime(c);
    mel_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MEL_EVENT_PLAY;
    ev.patch_id = 4;
    ev.seed = 0xaaaa;
    ev.velocity = 1.0f;
    ev.pitch = 1.1f;
    ev.priority = 50;
    CHECK(mel_runtime_post_event(a, &ev) == MEL_OK);
    CHECK(mel_runtime_post_event(b, &ev) == MEL_OK);
    CHECK(mel_runtime_post_event(c, &ev) == MEL_OK);
    float *out_a = calloc((size_t)frames * 2, sizeof(float));
    float *out_b = calloc((size_t)frames * 2, sizeof(float));
    float *out_c = calloc((size_t)frames * 2, sizeof(float));
    CHECK(out_a && out_b && out_c);
    uint64_t anchor_a = 1000000000ull;
    CHECK(mel_runtime_render(a, out_a, frames, 0, anchor_a, 1.0f) == MEL_OK);
    static const uint32_t partitions[] = {1, 7, 31, 64, 3, 128, 19, 256, 5, 512, 63, 127};
    uint64_t pos = 0;
    size_t pi = 0;
    while (pos < frames) {
        uint32_t n = partitions[pi++ % (sizeof(partitions) / sizeof(partitions[0]))];
        if (n > frames - pos) n = frames - (uint32_t)pos;
        CHECK(mel_runtime_render(b, out_b + pos * 2u, n, pos,
                                   anchor_a + (uint64_t)((double)pos * 1e9 / rate),
                                   1.0f) == MEL_OK);
        pos += n;
    }
    CHECK(mel_runtime_render(c, out_c, frames, 0, anchor_a, 1.0f) == MEL_OK);
    int same_partition = 1;
    int same_repeat = 1;
    for (size_t i = 0; i < (size_t)frames * 2u; ++i) {
        if (fabsf(out_a[i] - out_b[i]) > 2e-6f) same_partition = 0;
        if (out_a[i] != out_c[i]) same_repeat = 0;
    }
    CHECK(same_partition);
    CHECK(same_repeat);
    CHECK(all_finite_bounded(out_a, (size_t)frames * 2u));
    CHECK(!all_zero(out_a, (size_t)frames * 2u));
    mel_runtime_stats sa, sb;
    mel_runtime_get_stats(a, &sa);
    mel_runtime_get_stats(b, &sb);
    CHECK(sa.score_step == sb.score_step && sa.score_step > 0);
    CHECK(sa.rendered_frames == frames && sb.rendered_frames == frames);
    free(out_a); free(out_b); free(out_c);
    mel_runtime_destroy(a); mel_runtime_destroy(b); mel_runtime_destroy(c);
}

static void test_timestamps(void) {
    const uint32_t rate = 8000;
    mel_runtime *rt = mel_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MEL_PATCH_NOISE, 0, 400.0f, 0.04f, 1.0f);
    /*
     * Scheduled event at 20 ms (160 frames) after the block anchor.
     * The first rendered sample of a voice is zero because the attack starts
     * at age 0, so the first nonzero sample is at the trigger frame + 1.
     */
    const uint64_t anchor = 1000000000ull;
    mel_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MEL_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 7;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 20;
    ev.timestamp_ns = anchor + (uint64_t)(0.020 * 1e9);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    float out[400 * 2];
    CHECK(mel_runtime_render(rt, out, 400, 0, anchor, 1.0f) == MEL_OK);
    int first = -1;
    for (int i = 0; i < 400; ++i) {
        if (out[i * 2] != 0.0f || out[i * 2 + 1] != 0.0f) { first = i; break; }
    }
    CHECK(first >= 160 && first <= 162);

    /* Late/past timestamp is applied immediately at block start. */
    memset(out, 0, sizeof(out));
    ev.timestamp_ns = anchor - 500000000ull;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 32, 0, anchor, 1.0f) == MEL_OK);
    first = -1;
    for (int i = 0; i < 32; ++i) {
        if (out[i * 2] != 0.0f || out[i * 2 + 1] != 0.0f) { first = i; break; }
    }
    CHECK(first >= 0 && first <= 2);

    /* Future event is retained in pending storage across block partitions. */
    mel_runtime_destroy(rt);
    rt = mel_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MEL_PATCH_NOISE, 0, 400.0f, 0.04f, 1.0f);
    ev.timestamp_ns = anchor + (uint64_t)((double)200 * 1e9 / rate);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    float whole[400 * 2];
    memset(whole, 0, sizeof(whole));
    uint64_t f = 0;
    while (f < 400) {
        uint32_t n = 64;
        if (n > 400 - f) n = 400 - (uint32_t)f;
        CHECK(mel_runtime_render(rt, whole + f * 2u, n, f,
                                   anchor + (uint64_t)((double)f * 1e9 / rate),
                                   1.0f) == MEL_OK);
        if (f == 0) {
            mel_runtime_stats st;
            mel_runtime_get_stats(rt, &st);
            CHECK(st.pending_events == 1);
            CHECK(all_zero(whole, n * 2u));
        }
        f += n;
    }
    first = -1;
    for (int i = 0; i < 400; ++i) {
        if (whole[i * 2] != 0.0f || whole[i * 2 + 1] != 0.0f) { first = i; break; }
    }
    CHECK(first >= 200 && first <= 202);
    mel_runtime_destroy(rt);
}

static void test_zero_frame_drain(void) {
    mel_runtime *rt = mel_runtime_create(NULL, 8000, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MEL_PATCH_TONE, MEL_PATCH_FLAG_MUSIC, 220.0f, 0.2f, 0.4f);
    mel_layer_config layer;
    memset(&layer, 0, sizeof(layer));
    layer.patch_id = 1;
    layer.role = MEL_LAYER_ARP;
    layer.step_mask = 0xffff;
    layer.steps = 16;
    layer.gain = 0.5f;
    layer.base_freq = 220.0f;
    CHECK(mel_runtime_configure_score(rt, 240.0f, 4, 4, &layer, 1) == MEL_OK);
    mel_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MEL_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 3;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 10;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, NULL, 0, 0, 0, 1.0f) == MEL_OK);
    mel_runtime_stats st;
    mel_runtime_get_stats(rt, &st);
    CHECK(st.rendered_frames == 0);
    CHECK(st.score_step == 0);
    CHECK(st.pending_events >= 1);
    float out[64 * 2];
    CHECK(mel_runtime_render(rt, out, 64, 0, 0, 1.0f) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.rendered_frames == 64);
    CHECK(st.score_step >= 1);
    CHECK(all_finite_bounded(out, 128));
    mel_runtime_destroy(rt);
}

static void test_pause_resume_reset(void) {
    const uint32_t rate = 8000;
    mel_runtime *rt = mel_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MEL_PATCH_TONE, 0, 440.0f, 0.1f, 0.6f);
    mel_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MEL_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 9;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 10;

    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    mel_runtime_set_paused(rt, 1);
    CHECK(mel_runtime_is_paused(rt));
    float out[2048 * 2];
    CHECK(mel_runtime_render(rt, out, 128, 0, 0, 1.0f) == MEL_OK);
    CHECK(all_zero(out, 256));
    mel_runtime_set_paused(rt, 0);
    CHECK(!mel_runtime_is_paused(rt));
    /* The pre-pause event must have been discarded on resume. */
    CHECK(mel_runtime_render(rt, out, 128, 128, 0, 1.0f) == MEL_OK);
    CHECK(all_zero(out, 256));
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 128, 256, 0, 1.0f) == MEL_OK);
    CHECK(!all_zero(out, 256));

    /* Reset must clear active voices and future pending events. */
    memset(out, 0, sizeof(out));
    CHECK(mel_runtime_render(rt, out, 64, 384, 0, 1.0f) == MEL_OK);
    mel_runtime_reset(rt, 99);
    CHECK(mel_runtime_render(rt, out, 256, 448, 0, 1.0f) == MEL_OK);
    CHECK(all_zero(out, 512));
    mel_runtime_stats st;
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 0);
    CHECK(st.pending_events == 0);
    mel_runtime_destroy(rt);

    /* Reset discards queued stale events and pending events. */
    rt = mel_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MEL_PATCH_NOISE, 0, 400.0f, 0.05f, 0.8f);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    mel_runtime_reset(rt, 5);
    CHECK(mel_runtime_render(rt, out, 256, 0, 0, 1.0f) == MEL_OK);
    CHECK(all_zero(out, 512));
    const uint64_t base = 2000000000ull;
    ev.timestamp_ns = base + (uint64_t)(10.0 * 1e9);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 16, 0, base, 1.0f) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.pending_events == 1);
    mel_runtime_reset(rt, 6);
    memset(out, 0, sizeof(out));
    CHECK(mel_runtime_render(rt, out, 256, 16, base, 1.0f) == MEL_OK);
    CHECK(all_zero(out, 512));
    mel_runtime_destroy(rt);

    /* Sample-clocked score pause/resume: frozen while paused, no catch-up. */
    rt = mel_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MEL_PATCH_TONE, MEL_PATCH_FLAG_MUSIC, 220.0f, 0.03f, 0.4f);
    mel_layer_config layer;
    memset(&layer, 0, sizeof(layer));
    layer.patch_id = 1; layer.role = MEL_LAYER_ARP;
    layer.step_mask = 0xffff; layer.steps = 16;
    layer.gain = 0.4f; layer.base_freq = 220.0f;
    CHECK(mel_runtime_configure_score(rt, 240.0f, 4, 8, &layer, 1) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 1024, 0, 0, 1.0f) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    uint64_t before = st.score_step;
    CHECK(before >= 2);
    mel_runtime_set_paused(rt, 1);
    CHECK(mel_runtime_render(rt, out, 2048, 1024, 0, 1.0f) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.score_step == before);
    mel_runtime_set_paused(rt, 0);
    CHECK(mel_runtime_render(rt, out, 1024, 3072, 0, 1.0f) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    uint64_t delta = st.score_step - before;
    CHECK(delta >= 1 && delta <= before + 2);
    mel_runtime_destroy(rt);
}

static void test_priorities_and_limits(void) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.max_voices = 2;
    cfg.max_music_voices = 1;
    mel_runtime *rt = mel_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MEL_PATCH_TONE, 0, 220.0f, 1.0f, 0.2f);
    add_patch(rt, 2, MEL_PATCH_TONE, MEL_PATCH_FLAG_MUSIC, 220.0f, 1.0f, 0.2f);
    float out[16 * 2];
    mel_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MEL_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 1;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 5;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 8, 0, 0, 1.0f) == MEL_OK);
    mel_runtime_stats st;
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 2);
    CHECK(st.dropped_voices == 0);
    ev.priority = 4;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 8, 8, 0, 1.0f) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 2);
    CHECK(st.dropped_voices == 1);
    ev.priority = 6;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 8, 16, 0, 1.0f) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 2);
    CHECK(st.dropped_voices == 1);
    mel_runtime_destroy(rt);

    cfg.max_voices = 4;
    cfg.max_music_voices = 1;
    rt = mel_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 2, MEL_PATCH_TONE, MEL_PATCH_FLAG_MUSIC, 220.0f, 1.0f, 0.2f);
    ev.patch_id = 2;
    ev.priority = 5;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 8, 0, 0, 1.0f) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 1);
    CHECK(st.dropped_voices == 1);
    mel_runtime_destroy(rt);
}

static void test_queue_and_budget(void) {
    mel_runtime *rt = mel_runtime_create(NULL, 8000, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MEL_PATCH_TONE, 0, 220.0f, 1.0f, 0.1f);
    mel_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MEL_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 1;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 1;
    int saw_full = 0;
    for (int i = 0; i < 300; ++i) {
        if (mel_runtime_post_event(rt, &ev) == MEL_ERR_FULL) saw_full = 1;
    }
    CHECK(saw_full);
    mel_runtime_stats st;
    mel_runtime_get_stats(rt, &st);
    CHECK(st.dropped_events >= 44);
    mel_runtime_destroy(rt);

    rt = mel_runtime_create(NULL, 8000, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MEL_PATCH_TONE, 0, 220.0f, 1.0f, 0.1f);
    float out[8];
    const uint64_t base = 1000000000ull;
    ev.timestamp_ns = base + (uint64_t)(10.0 * 1e9);
    for (int i = 0; i < 70; ++i) {
        ev.seed = (uint32_t)(i + 1);
        CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    }
    /* 70 future events: first render drains at most 64 into pending. */
    CHECK(mel_runtime_render(rt, out, 1, 0, base, 1.0f) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.pending_events == 64);
    CHECK(mel_runtime_render(rt, NULL, 0, 1, base, 1.0f) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.pending_events == 70);
    /* Pending capacity is bounded at 128; overflow increments its counter. */
    for (int i = 0; i < 300; ++i) {
        ev.timestamp_ns = base + (uint64_t)(20.0 * 1e9);
        ev.seed = (uint32_t)(i + 1000);
        (void)mel_runtime_post_event(rt, &ev);
    }
    for (int i = 0; i < 6; ++i) {
        CHECK(mel_runtime_render(rt, out, 1, 10 + (uint64_t)i, base, 1.0f) == MEL_OK);
    }
    mel_runtime_get_stats(rt, &st);
    CHECK(st.pending_events <= MEL_PENDING_EVENTS);
    CHECK(st.dropped_future_events > 0);
    mel_runtime_destroy(rt);
}

static void test_parameters_effects_and_duck(void) {
    /* Parameterized variation and deterministic repeats. */
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.max_voices = 8;
    mel_runtime *a = mel_runtime_create(&cfg, 8000, NULL, 0);
    mel_runtime *b = mel_runtime_create(&cfg, 8000, NULL, 0);
    mel_runtime *c = mel_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(a && b && c);
    if (!a || !b || !c) return;
    add_patch(a, 1, MEL_PATCH_NOISE, 0, 400.0f, 0.08f, 0.5f);
    add_patch(b, 1, MEL_PATCH_NOISE, 0, 400.0f, 0.08f, 0.5f);
    add_patch(c, 1, MEL_PATCH_NOISE, 0, 400.0f, 0.08f, 0.5f);
    mel_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MEL_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 42;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 10;
    ev.params[0] = -1.0f;
    ev.params[1] = 1.0f;
    ev.params[2] = 1.0f;
    CHECK(mel_runtime_post_event(a, &ev) == MEL_OK);
    CHECK(mel_runtime_post_event(b, &ev) == MEL_OK);
    ev.params[0] = 1.0f;
    CHECK(mel_runtime_post_event(c, &ev) == MEL_OK);
    float oa[512 * 2], ob[512 * 2], oc[512 * 2];
    CHECK(mel_runtime_render(a, oa, 512, 0, 0, 1.0f) == MEL_OK);
    CHECK(mel_runtime_render(b, ob, 512, 0, 0, 1.0f) == MEL_OK);
    CHECK(mel_runtime_render(c, oc, 512, 0, 0, 1.0f) == MEL_OK);
    CHECK(memcmp(oa, ob, sizeof(oa)) == 0);
    CHECK(memcmp(oa, oc, sizeof(oa)) != 0);
    mel_runtime_destroy(a); mel_runtime_destroy(b); mel_runtime_destroy(c);

    /* Delay on the music bus leaves a deterministic tail after the voice. */
    a = mel_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(a != NULL);
    add_patch(a, 1, MEL_PATCH_TONE, MEL_PATCH_FLAG_MUSIC, 330.0f, 0.01f, 0.6f);
    mel_effects_config fx;
    mel_effects_config_default(&fx);
    fx.delay_time_s = 0.02f;
    fx.delay_feedback = 0.4f;
    fx.delay_mix = 0.8f;
    fx.music_gain = 1.0f;
    fx.sfx_gain = 1.0f;
    CHECK(mel_runtime_configure_effects(a, &fx) == MEL_OK);
    ev.patch_id = 1;
    ev.params[0] = 0.0f;
    ev.flags = 0;
    ev.priority = 10;
    CHECK(mel_runtime_post_event(a, &ev) == MEL_OK);
    CHECK(mel_runtime_render(a, oa, 512, 0, 0, 1.0f) == MEL_OK);
    double tail = 0.0;
    for (int i = 240; i < 500; ++i) {
        tail += (double)oa[i * 2] * oa[i * 2] + (double)oa[i * 2 + 1] * oa[i * 2 + 1];
    }
    CHECK(tail > 1e-8);
    CHECK(all_finite_bounded(oa, 1024));
    mel_runtime_destroy(a);

    /* Loud drive/limiter stays finite and bounded; duck lowers music energy. */
    a = mel_runtime_create(&cfg, 8000, NULL, 0);
    b = mel_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(a && b);
    add_patch(a, 1, MEL_PATCH_FM, MEL_PATCH_FLAG_MUSIC, 150.0f, 0.2f, 1.5f);
    add_patch(b, 1, MEL_PATCH_FM, MEL_PATCH_FLAG_MUSIC, 150.0f, 0.2f, 1.5f);
    mel_effects_config loud;
    mel_effects_config_default(&loud);
    loud.drive = 8.0f;
    loud.duck_depth = 0.75f;
    loud.duck_release_s = 0.2f;
    loud.music_gain = 1.0f;
    CHECK(mel_runtime_configure_effects(a, &loud) == MEL_OK);
    CHECK(mel_runtime_configure_effects(b, &loud) == MEL_OK);
    ev.patch_id = 1;
    ev.seed = 77;
    ev.velocity = 2.0f;
    ev.pitch = 1.0f;
    ev.priority = 10;
    ev.flags = 0;
    for (int i = 0; i < 12; ++i) CHECK(mel_runtime_post_event(a, &ev) == MEL_OK);
    for (int i = 0; i < 12; ++i) {
        ev.seed = (uint32_t)(77 + i);
        CHECK(mel_runtime_post_event(b, &ev) == MEL_OK);
    }
    CHECK(mel_runtime_render(a, oa, 64, 0, 0, 1.0f) == MEL_OK);
    CHECK(mel_runtime_render(b, ob, 64, 0, 0, 1.0f) == MEL_OK);
    CHECK(all_finite_bounded(oa, 128));
    mel_runtime_destroy(a); mel_runtime_destroy(b);

    /* DUCK event reduces music level relative to an unducked reference. */
    a = mel_runtime_create(&cfg, 8000, NULL, 0);
    b = mel_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(a && b);
    add_patch(a, 1, MEL_PATCH_TONE, MEL_PATCH_FLAG_MUSIC, 220.0f, 0.15f, 0.5f);
    add_patch(b, 1, MEL_PATCH_TONE, MEL_PATCH_FLAG_MUSIC, 220.0f, 0.15f, 0.5f);
    mel_effects_config duckfx;
    mel_effects_config_default(&duckfx);
    duckfx.duck_depth = 0.9f;
    duckfx.duck_release_s = 0.1f;
    duckfx.music_gain = 1.0f;
    CHECK(mel_runtime_configure_effects(a, &duckfx) == MEL_OK);
    CHECK(mel_runtime_configure_effects(b, &duckfx) == MEL_OK);
    ev.patch_id = 1; ev.seed = 5; ev.velocity = 1.0f; ev.pitch = 1.0f; ev.priority = 5; ev.flags = 0;
    CHECK(mel_runtime_post_event(a, &ev) == MEL_OK);
    CHECK(mel_runtime_post_event(b, &ev) == MEL_OK);
    mel_event duck;
    memset(&duck, 0, sizeof(duck));
    duck.type = MEL_EVENT_DUCK;
    duck.params[0] = 0.9f;
    duck.params[1] = 0.1f;
    CHECK(mel_runtime_post_event(b, &duck) == MEL_OK);
    CHECK(mel_runtime_render(a, oa, 128, 0, 0, 1.0f) == MEL_OK);
    CHECK(mel_runtime_render(b, ob, 128, 0, 0, 1.0f) == MEL_OK);
    double ea = 0.0, eb = 0.0;
    for (int i = 0; i < 128; ++i) {
        ea += (double)oa[i * 2] * oa[i * 2];
        eb += (double)ob[i * 2] * ob[i * 2];
    }
    CHECK(ea > 0.0);
    CHECK(eb < ea);
    mel_runtime_destroy(a); mel_runtime_destroy(b);
}

static void test_samples_and_buses(void) {
    const uint32_t rate = 8000;
    mel_runtime *rt = mel_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    float stereo[400];
    for (int i = 0; i < 200; ++i) {
        stereo[i * 2] = 0.8f;
        stereo[i * 2 + 1] = -0.2f;
    }
    mel_sample sample;
    memset(&sample, 0, sizeof(sample));
    sample.id = 1;
    sample.samples = stereo;
    sample.frames = 200;
    sample.channels = 2;
    sample.sample_rate = rate;
    sample.loop = 1;
    sample.loop_start = 0;
    sample.loop_end = 200;
    CHECK(mel_runtime_register_sample(rt, &sample) == MEL_OK);
    mel_patch p;
    mel_patch_default(&p);
    p.id = 1;
    p.kind = MEL_PATCH_SAMPLE;
    p.sample_id = 1;
    p.duration_s = 0.2f;
    p.gain = 1.0f;
    p.attack_s = 0.0001f;
    p.flags = MEL_PATCH_FLAG_MUSIC;
    CHECK(mel_runtime_register_patch(rt, &p) == MEL_OK);
    mel_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MEL_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 1;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 10;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    float out[256 * 2];
    CHECK(mel_runtime_render(rt, out, 64, 0, 0, 1.0f) == MEL_OK);
    /* Left channel is positive, right is negative after the first sample. */
    int left_pos = 0, right_neg = 0;
    for (int i = 4; i < 64; ++i) {
        if (out[i * 2] < -0.01f) left_pos = 0;
        if (out[i * 2 + 1] > 0.01f) right_neg = 0;
        if (out[i * 2] > 0.01f) left_pos = 1;
        if (out[i * 2 + 1] < -0.001f) right_neg = 1;
    }
    CHECK(left_pos && right_neg);
    /* Loop keeps producing after the sample length. */
    CHECK(mel_runtime_render(rt, out, 256, 64, 0, 1.0f) == MEL_OK);
    CHECK(!all_zero(out + 200, 256));
    CHECK(all_finite_bounded(out, 512));
    mel_runtime_destroy(rt);

    /* Split boundary: dry mono spatial source, stereo 2D non-spatial bus. */
    rt = mel_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MEL_PATCH_NOISE, 0, 500.0f, 0.1f, 0.8f);
    ev.patch_id = 1;
    ev.flags = MEL_EVENT_FLAG_SPATIAL;
    ev.position[0] = 1.0f;
    ev.position[1] = 2.0f;
    ev.position[2] = -3.0f;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    float stereo_2d[64 * 2];
    float dry[64];
    mel_source_block info[2];
    memset(stereo_2d, 0, sizeof(stereo_2d));
    int count = mel_runtime_render_buses(rt, stereo_2d, dry, 2, info, 64, 0, 0, 1.0f);
    CHECK(count == 1);
    CHECK(all_zero(stereo_2d, 128));
    CHECK(!all_zero(dry, 64));
    CHECK(info[0].position[0] == 1.0f && info[0].position[1] == 2.0f &&
          info[0].position[2] == -3.0f);
    CHECK(info[1].gain == 0.0f);
    mel_runtime_destroy(rt);

    rt = mel_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MEL_PATCH_TONE, MEL_PATCH_FLAG_MUSIC, 220.0f, 0.1f, 0.5f);
    ev.patch_id = 1;
    ev.flags = MEL_EVENT_FLAG_MUSIC;
    ev.position[0] = 0.0f;
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_render_buses(rt, stereo_2d, dry, 1, info, 128, 0, 0, 1.0f) == 0);
    CHECK(!all_zero(stereo_2d, 256));
    mel_runtime_destroy(rt);
}


static void test_limits_and_custom_validation(void) {
    mel_limits limits;
    memset(&limits, 0xa5, sizeof(limits));
    mel_get_limits(&limits);
    CHECK(limits.abi_version == MEL_ABI_VERSION);
    CHECK(limits.max_voices == MEL_MAX_VOICES);
    CHECK(limits.max_patches == MEL_MAX_PATCHES);
    CHECK(limits.max_samples == MEL_MAX_SAMPLES);
    CHECK(limits.max_layers == MEL_MAX_LAYERS);
    CHECK(limits.max_partials == MEL_MAX_PARTIALS);
    CHECK(limits.max_event_params == MEL_MAX_EVENT_PARAMS);
    CHECK(limits.max_steps == MEL_MAX_STEPS);
    CHECK(limits.event_queue_capacity == MEL_EVENT_QUEUE_CAPACITY);
    CHECK(limits.pending_events == MEL_PENDING_EVENTS);
    CHECK(limits.drain_budget == MEL_DRAIN_BUDGET);
    CHECK(limits.sample_rate_min == MEL_SAMPLE_RATE_MIN);
    CHECK(limits.sample_rate_max == MEL_SAMPLE_RATE_MAX);
    CHECK(limits.default_block_frames == MEL_DEFAULT_BLOCK_FRAMES);
    mel_get_limits(NULL);

    mel_runtime *rt = mel_runtime_create(NULL, 8000, NULL, 0);
    CHECK(rt != NULL);
    if (!rt) return;
    mel_patch p;
    mel_patch_default(&p);
    p.id = 1;
    p.kind = MEL_PATCH_CUSTOM; /* generator is NULL => invalid */
    CHECK(mel_runtime_register_patch(rt, &p) == MEL_ERR_INVALID);
    p.kind = 999;
    CHECK(mel_runtime_register_patch(rt, &p) == MEL_ERR_INVALID);

    mel_layer_config layer;
    memset(&layer, 0, sizeof(layer));
    CHECK(mel_runtime_configure_score(rt, 120.0f, 4, 4, &layer, 1) ==
          MEL_ERR_INVALID); /* missing patch */
    add_patch(rt, 1, MEL_PATCH_TONE, 0, 220.0f, 0.1f, 0.5f);
    layer.patch_id = 1;
    layer.steps = MEL_MAX_STEPS + 1u;
    CHECK(mel_runtime_configure_score(rt, 120.0f, 4, 4, &layer, 1) ==
          MEL_ERR_INVALID);
    /* Zero built-in layers is valid (useful with a step callback). */
    CHECK(mel_runtime_configure_score(rt, 120.0f, 4, 4, NULL, 0) == MEL_OK);
    mel_runtime_destroy(rt);
}

static void custom_sine_generator(void *user, float *state, float age_s,
                                  float dt, float sample_rate, float pitch,
                                  float velocity, float *out_l, float *out_r) {
    (void)user;
    (void)age_s;
    (void)velocity;
    if (sample_rate <= 0.0f) sample_rate = 48000.0f;
    const float freq = 220.0f * (pitch > 0.0f ? pitch : 1.0f);
    state[0] += freq * dt;
    if (state[0] >= 1.0f) state[0] -= (float)((int)state[0]);
    const float value = sinf((float)(2.0 * M_PI) * state[0]) * 0.5f;
    state[1] += 1.0f;
    if (out_l) *out_l = value;
    if (out_r) *out_r = -value * 0.5f;
}

static void test_custom_generator(void) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.max_voices = 4;
    mel_runtime *a = mel_runtime_create(&cfg, 8000, NULL, 0);
    mel_runtime *b = mel_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(a && b);
    if (!a || !b) return;
    for (int i = 0; i < 2; ++i) {
        mel_runtime *rt = i == 0 ? a : b;
        mel_patch p;
        mel_patch_default(&p);
        p.id = 1;
        p.kind = MEL_PATCH_CUSTOM;
        p.generator = custom_sine_generator;
        p.generator_user = NULL;
        p.generator_state[0] = 0.25f;
        p.generator_state[1] = 0.0f;
        p.duration_s = 0.2f;
        p.gain = 0.8f;
        p.attack_s = 0.0001f;
        p.decay = 0.0f;
        CHECK(mel_runtime_register_patch(rt, &p) == MEL_OK);
    }
    mel_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MEL_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 1;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 10;
    CHECK(mel_runtime_post_event(a, &ev) == MEL_OK);
    CHECK(mel_runtime_post_event(b, &ev) == MEL_OK);
    float oa[256 * 2], ob[256 * 2];
    CHECK(mel_runtime_render(a, oa, 256, 0, 0, 1.0f) == MEL_OK);
    CHECK(mel_runtime_render(b, ob, 256, 0, 0, 1.0f) == MEL_OK);
    CHECK(memcmp(oa, ob, sizeof(oa)) == 0);
    CHECK(all_finite_bounded(oa, 512));
    CHECK(!all_zero(oa, 512));
    /* Stereo output from the callback is preserved (right is inverted/quiet). */
    int opposite = 0;
    for (int i = 4; i < 64; ++i) {
        if ((oa[i * 2] > 0.01f && oa[i * 2 + 1] < -0.005f) ||
            (oa[i * 2] < -0.01f && oa[i * 2 + 1] > 0.005f)) opposite++;
    }
    CHECK(opposite > 8);
    mel_runtime_destroy(a);
    mel_runtime_destroy(b);
}

static void count_step_callback(void *user, uint64_t step, uint32_t bar,
                                uint32_t step_in_bar) {
    uint64_t *counts = (uint64_t *)user;
    counts[0]++;
    counts[1] = step;
    counts[2] = bar;
    counts[3] = step_in_bar;
}

static void test_patterns_and_step_callback(void) {
    const uint32_t rate = 8000;
    /* 240 bpm, 4 steps/beat, 4 beats/bar => 16 steps/bar, 500 frames/step. */
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.seed = 42;
    uint64_t counts[4] = {0};
    cfg.step_callback = count_step_callback;
    cfg.step_user = counts;
    mel_runtime *rt = mel_runtime_create(&cfg, rate, NULL, 0);
    CHECK(rt != NULL);
    if (!rt) return;
    CHECK(mel_runtime_configure_score(rt, 240.0f, 4, 4, NULL, 0) == MEL_OK);
    float out[500 * 4 * 2];
    CHECK(mel_runtime_render(rt, out, 500 * 4, 0, 0, 1.0f) == MEL_OK);
    CHECK(counts[0] >= 4);
    CHECK(counts[1] == counts[0] - 1);
    CHECK(counts[2] == counts[1] / 16);
    CHECK(counts[3] == counts[1] % 16);
    /* Paused: no callback and no score advance. */
    {
        const uint64_t before = counts[0];
        mel_runtime_set_paused(rt, 1);
        CHECK(mel_runtime_render(rt, out, 500 * 4, 2000, 0, 1.0f) == MEL_OK);
        CHECK(counts[0] == before);
        mel_runtime_set_paused(rt, 0);
        CHECK(mel_runtime_render(rt, out, 500, 4000, 0, 1.0f) == MEL_OK);
        CHECK(counts[0] == before + 1);
    }
    mel_runtime_destroy(rt);

    /* 32-step patterns and A/B bar patterns both affect deterministic output. */
    const uint32_t frames = 500 * 12;
    mel_runtime *a = mel_runtime_create(&cfg, rate, NULL, 0);
    mel_runtime *b = mel_runtime_create(&cfg, rate, NULL, 0);
    mel_runtime *c = mel_runtime_create(&cfg, rate, NULL, 0);
    CHECK(a && b && c);
    if (!a || !b || !c) return;
    mel_runtime *rts[3] = {a, b, c};
    for (int i = 0; i < 3; ++i) {
        add_patch(rts[i], 1, MEL_PATCH_TONE, MEL_PATCH_FLAG_MUSIC, 220.0f,
                  0.08f, 0.6f);
        mel_layer_config layer;
        memset(&layer, 0, sizeof(layer));
        layer.patch_id = 1;
        layer.role = MEL_LAYER_ARP;
        layer.steps = 4;
        layer.gain = 0.8f;
        layer.base_freq = 220.0f;
        if (i == 0) {
            layer.step_mask = 0x1u; /* pattern A: step 0 */
        } else if (i == 1) {
            layer.step_mask = 0x2u; /* pattern B: step 1 */
        } else {
            layer.step_mask = 0x1u;
            layer.pattern_b_mask = 0x2u;
            layer.pattern_b_every_bars = 1; /* alternate bars */
        }
        CHECK(mel_runtime_configure_score(rts[i], 240.0f, 1, 4, &layer, 1) ==
              MEL_OK);
    }
    float *oa = calloc((size_t)frames * 2u, sizeof(float));
    float *ob = calloc((size_t)frames * 2u, sizeof(float));
    float *oc = calloc((size_t)frames * 2u, sizeof(float));
    CHECK(oa && ob && oc);
    if (!oa || !ob || !oc) {
        free(oa); free(ob); free(oc);
        mel_runtime_destroy(a); mel_runtime_destroy(b); mel_runtime_destroy(c);
        return;
    }
    CHECK(mel_runtime_render(a, oa, frames, 0, 0, 1.0f) == MEL_OK);
    CHECK(mel_runtime_render(b, ob, frames, 0, 0, 1.0f) == MEL_OK);
    CHECK(mel_runtime_render(c, oc, frames, 0, 0, 1.0f) == MEL_OK);
    CHECK(!all_zero(oa, (size_t)frames * 2u));
    CHECK(!all_zero(ob, (size_t)frames * 2u));
    CHECK(!all_zero(oc, (size_t)frames * 2u));
    CHECK(memcmp(oa, ob, (size_t)frames * 2u * sizeof(float)) != 0);
    CHECK(memcmp(oa, oc, (size_t)frames * 2u * sizeof(float)) != 0);
    CHECK(memcmp(ob, oc, (size_t)frames * 2u * sizeof(float)) != 0);
    CHECK(all_finite_bounded(oc, (size_t)frames * 2u));
    free(oa); free(ob); free(oc);
    mel_runtime_destroy(a); mel_runtime_destroy(b); mel_runtime_destroy(c);

    /* A 32-step pattern using the highest mask bit is valid and audible. */
    rt = mel_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    if (!rt) return;
    add_patch(rt, 1, MEL_PATCH_NOISE, 0, 400.0f, 0.05f, 0.8f);
    mel_layer_config layer;
    memset(&layer, 0, sizeof(layer));
    layer.patch_id = 1;
    layer.role = MEL_LAYER_PERC;
    layer.steps = 32;
    layer.step_mask = 1u << 31;
    layer.gain = 0.8f;
    layer.base_freq = 400.0f;
    CHECK(mel_runtime_configure_score(rt, 240.0f, 4, 4, &layer, 1) == MEL_OK);
    /* 32 steps * 500 frames at 240 bpm/4 steps per beat; 0.4s per step. */
    float *long_out = calloc((size_t)500 * 34 * 2, sizeof(float));
    CHECK(long_out != NULL);
    if (long_out) {
        CHECK(mel_runtime_render(rt, long_out, 500 * 34, 0, 0, 1.0f) == MEL_OK);
        CHECK(all_finite_bounded(long_out, (size_t)500 * 34 * 2));
        /* The high mask bit can only fire at step 31, near frame 15500. */
        CHECK(all_zero(long_out, 500 * 30 * 2));
        CHECK(!all_zero(long_out + 500 * 31 * 2, 500 * 2));
        free(long_out);
    }
    mel_runtime_destroy(rt);
}

int main(void) {
    test_config_validation();
    test_dsp_stability();
    test_determinism_and_block_partition();
    test_timestamps();
    test_zero_frame_drain();
    test_pause_resume_reset();
    test_priorities_and_limits();
    test_queue_and_budget();
    test_parameters_effects_and_duck();
    test_samples_and_buses();
    test_limits_and_custom_validation();
    test_custom_generator();
    test_patterns_and_step_callback();
    if (failures) {
        fprintf(stderr, "test_mel: %d failure(s)\n", failures);
        return 1;
    }
    printf("all Melos core tests passed\n");
    return 0;
}
