/* SPDX-License-Identifier: MPL-2.0 */
#include "melos.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        failures++; \
    } \
} while (0)

static void add_patch(melos_runtime *rt, uint32_t id, uint32_t kind,
                      uint32_t flags, float freq, float dur, float gain) {
    melos_patch p;
    melos_patch_default(&p);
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
    p.index = kind == MELOS_PATCH_FM_BUZZ ? 0.8f : 0.0f;
    CHECK(melos_runtime_register_patch(rt, &p) == MELOS_OK);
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
    melos_runtime_config cfg;
    melos_runtime_config_default(&cfg);
    CHECK(cfg.max_voices == 32);
    CHECK(cfg.sample_rate == 48000);
    CHECK(cfg.max_music_voices == 0);
    char err[64] = {0};
    CHECK(melos_runtime_create(NULL, 7999, err, sizeof(err)) == NULL);
    CHECK(err[0] != 0);
    CHECK(melos_runtime_create(NULL, 192001, NULL, 0) == NULL);
    melos_runtime *rt = melos_runtime_create(NULL, 8000, NULL, 0);
    CHECK(rt != NULL);
    CHECK(melos_runtime_sample_rate(rt) == 8000);
    CHECK(melos_runtime_max_voices(rt) == 32);
    melos_runtime_destroy(rt);
    rt = melos_runtime_create(&cfg, 0, NULL, 0);
    CHECK(rt != NULL);
    CHECK(melos_runtime_sample_rate(rt) == 48000);
    melos_runtime_destroy(rt);
    melos_runtime_destroy(NULL);
}

static void test_dsp_stability(void) {
    static const uint32_t rates[] = {8000, 48000, 192000};
    static const uint32_t kinds[] = {
        MELOS_PATCH_MODAL, MELOS_PATCH_FREEZE, MELOS_PATCH_FM_BUZZ,
        MELOS_PATCH_TONE, MELOS_PATCH_NOISE
    };
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
        melos_runtime_config cfg;
        melos_runtime_config_default(&cfg);
        cfg.max_voices = 16;
        melos_runtime *rt = melos_runtime_create(&cfg, rates[r], NULL, 0);
        CHECK(rt != NULL);
        if (!rt) continue;
        for (uint32_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
            add_patch(rt, k + 1, kinds[k], 0, 180.0f + 40.0f * (float)k,
                      0.02f, 0.4f);
            float vel = 1.0f;
            float pitch = 1.0f + 0.1f * (float)k;
            float params[4] = {0.0f, 1.0f, 1.0f, 0.0f};
            melos_event ev;
            memset(&ev, 0, sizeof(ev));
            ev.type = MELOS_EVENT_PLAY;
            ev.patch_id = k + 1;
            ev.seed = 100u + k;
            ev.velocity = vel;
            ev.pitch = pitch;
            ev.priority = 10;
            memcpy(ev.params, params, sizeof(params));
            CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
        }
        float out[1024 * 2];
        uint64_t frame = 0;
        int nonzero = 0;
        for (int block = 0; block < 8; ++block) {
            CHECK(melos_runtime_render(rt, out, 128, frame,
                                       (uint64_t)((double)frame * 1e9 / rates[r]),
                                       1.0f) == MELOS_OK);
            CHECK(all_finite_bounded(out, 256));
            if (!all_zero(out, 256)) nonzero = 1;
            frame += 128;
        }
        CHECK(nonzero);
        melos_runtime_stats st;
        melos_runtime_get_stats(rt, &st);
        CHECK(st.rendered_frames == 1024);
        CHECK(st.active_voices <= 16);
        melos_runtime_destroy(rt);
    }
}

static void setup_deterministic_runtime(melos_runtime *rt) {
    add_patch(rt, 1, MELOS_PATCH_TONE, MELOS_PATCH_FLAG_MUSIC, 55.0f, 0.2f, 0.35f);
    add_patch(rt, 2, MELOS_PATCH_MODAL, MELOS_PATCH_FLAG_MUSIC, 220.0f, 0.2f, 0.35f);
    add_patch(rt, 3, MELOS_PATCH_TONE, MELOS_PATCH_FLAG_MUSIC, 110.0f, 0.3f, 0.25f);
    add_patch(rt, 4, MELOS_PATCH_NOISE, 0, 300.0f, 0.12f, 0.45f);
    melos_layer_config layers[4];
    memset(layers, 0, sizeof(layers));
    layers[0].patch_id = 1; layers[0].role = MELOS_LAYER_SUB;
    layers[0].step_mask = 0x5555; layers[0].steps = 16;
    layers[0].gain = 0.5f; layers[0].base_freq = 55.0f;
    layers[1].patch_id = 2; layers[1].role = MELOS_LAYER_ARP;
    layers[1].step_mask = 0xffff; layers[1].steps = 16;
    layers[1].gain = 0.35f; layers[1].base_freq = 220.0f;
    layers[1].min_intensity = 0.2f;
    layers[2].patch_id = 3; layers[2].role = MELOS_LAYER_PAD;
    layers[2].step_mask = 0x1111; layers[2].steps = 16;
    layers[2].gain = 0.25f; layers[2].base_freq = 110.0f;
    layers[3].patch_id = 4; layers[3].role = MELOS_LAYER_PERC;
    layers[3].step_mask = 0xaaaa; layers[3].steps = 16;
    layers[3].gain = 0.4f; layers[3].base_freq = 300.0f;
    CHECK(melos_runtime_configure_score(rt, 150.0f, 4, 4, layers, 4) == MELOS_OK);
    melos_effects_config fx;
    melos_effects_config_default(&fx);
    fx.delay_time_s = 0.07f;
    fx.delay_feedback = 0.3f;
    fx.delay_mix = 0.35f;
    fx.chorus_depth_s = 0.004f;
    fx.chorus_mix = 0.3f;
    fx.drive = 1.7f;
    CHECK(melos_runtime_configure_effects(rt, &fx) == MELOS_OK);
    melos_runtime_set_control(rt, MELOS_CONTROL_INTENSITY, 0.8f);
    melos_runtime_set_control(rt, MELOS_CONTROL_SPEED, 0.6f);
    melos_runtime_set_control(rt, MELOS_CONTROL_COMBAT, 0.5f);
    melos_runtime_set_control(rt, MELOS_CONTROL_HOOK_TENSION, 0.3f);
}

static void test_determinism_and_block_partition(void) {
    const uint32_t rate = 16000;
    const uint32_t frames = 4096;
    melos_runtime_config cfg;
    melos_runtime_config_default(&cfg);
    cfg.max_voices = 32;
    cfg.seed = 123456u;
    melos_runtime *a = melos_runtime_create(&cfg, rate, NULL, 0);
    melos_runtime *b = melos_runtime_create(&cfg, rate, NULL, 0);
    melos_runtime *c = melos_runtime_create(&cfg, rate, NULL, 0);
    CHECK(a && b && c);
    if (!a || !b || !c) return;
    setup_deterministic_runtime(a);
    setup_deterministic_runtime(b);
    setup_deterministic_runtime(c);
    melos_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MELOS_EVENT_PLAY;
    ev.patch_id = 4;
    ev.seed = 0xaaaa;
    ev.velocity = 1.0f;
    ev.pitch = 1.1f;
    ev.priority = 50;
    CHECK(melos_runtime_post_event(a, &ev) == MELOS_OK);
    CHECK(melos_runtime_post_event(b, &ev) == MELOS_OK);
    CHECK(melos_runtime_post_event(c, &ev) == MELOS_OK);
    float *out_a = calloc((size_t)frames * 2, sizeof(float));
    float *out_b = calloc((size_t)frames * 2, sizeof(float));
    float *out_c = calloc((size_t)frames * 2, sizeof(float));
    CHECK(out_a && out_b && out_c);
    uint64_t anchor_a = 1000000000ull;
    CHECK(melos_runtime_render(a, out_a, frames, 0, anchor_a, 1.0f) == MELOS_OK);
    static const uint32_t partitions[] = {1, 7, 31, 64, 3, 128, 19, 256, 5, 512, 63, 127};
    uint64_t pos = 0;
    size_t pi = 0;
    while (pos < frames) {
        uint32_t n = partitions[pi++ % (sizeof(partitions) / sizeof(partitions[0]))];
        if (n > frames - pos) n = frames - (uint32_t)pos;
        CHECK(melos_runtime_render(b, out_b + pos * 2u, n, pos,
                                   anchor_a + (uint64_t)((double)pos * 1e9 / rate),
                                   1.0f) == MELOS_OK);
        pos += n;
    }
    CHECK(melos_runtime_render(c, out_c, frames, 0, anchor_a, 1.0f) == MELOS_OK);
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
    melos_runtime_stats sa, sb;
    melos_runtime_get_stats(a, &sa);
    melos_runtime_get_stats(b, &sb);
    CHECK(sa.score_step == sb.score_step && sa.score_step > 0);
    CHECK(sa.rendered_frames == frames && sb.rendered_frames == frames);
    free(out_a); free(out_b); free(out_c);
    melos_runtime_destroy(a); melos_runtime_destroy(b); melos_runtime_destroy(c);
}

static void test_timestamps(void) {
    const uint32_t rate = 8000;
    melos_runtime *rt = melos_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MELOS_PATCH_NOISE, 0, 400.0f, 0.04f, 1.0f);
    /*
     * Scheduled event at 20 ms (160 frames) after the block anchor.
     * The first rendered sample of a voice is zero because the attack starts
     * at age 0, so the first nonzero sample is at the trigger frame + 1.
     */
    const uint64_t anchor = 1000000000ull;
    melos_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MELOS_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 7;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 20;
    ev.timestamp_ns = anchor + (uint64_t)(0.020 * 1e9);
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    float out[400 * 2];
    CHECK(melos_runtime_render(rt, out, 400, 0, anchor, 1.0f) == MELOS_OK);
    int first = -1;
    for (int i = 0; i < 400; ++i) {
        if (out[i * 2] != 0.0f || out[i * 2 + 1] != 0.0f) { first = i; break; }
    }
    CHECK(first >= 160 && first <= 162);

    /* Late/past timestamp is applied immediately at block start. */
    memset(out, 0, sizeof(out));
    ev.timestamp_ns = anchor - 500000000ull;
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    CHECK(melos_runtime_render(rt, out, 32, 0, anchor, 1.0f) == MELOS_OK);
    first = -1;
    for (int i = 0; i < 32; ++i) {
        if (out[i * 2] != 0.0f || out[i * 2 + 1] != 0.0f) { first = i; break; }
    }
    CHECK(first >= 0 && first <= 2);

    /* Future event is retained in pending storage across block partitions. */
    melos_runtime_destroy(rt);
    rt = melos_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MELOS_PATCH_NOISE, 0, 400.0f, 0.04f, 1.0f);
    ev.timestamp_ns = anchor + (uint64_t)((double)200 * 1e9 / rate);
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    float whole[400 * 2];
    memset(whole, 0, sizeof(whole));
    uint64_t f = 0;
    while (f < 400) {
        uint32_t n = 64;
        if (n > 400 - f) n = 400 - (uint32_t)f;
        CHECK(melos_runtime_render(rt, whole + f * 2u, n, f,
                                   anchor + (uint64_t)((double)f * 1e9 / rate),
                                   1.0f) == MELOS_OK);
        if (f == 0) {
            melos_runtime_stats st;
            melos_runtime_get_stats(rt, &st);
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
    melos_runtime_destroy(rt);
}

static void test_zero_frame_drain(void) {
    melos_runtime *rt = melos_runtime_create(NULL, 8000, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MELOS_PATCH_TONE, MELOS_PATCH_FLAG_MUSIC, 220.0f, 0.2f, 0.4f);
    melos_layer_config layer;
    memset(&layer, 0, sizeof(layer));
    layer.patch_id = 1;
    layer.role = MELOS_LAYER_ARP;
    layer.step_mask = 0xffff;
    layer.steps = 16;
    layer.gain = 0.5f;
    layer.base_freq = 220.0f;
    CHECK(melos_runtime_configure_score(rt, 240.0f, 4, 4, &layer, 1) == MELOS_OK);
    melos_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MELOS_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 3;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 10;
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    CHECK(melos_runtime_render(rt, NULL, 0, 0, 0, 1.0f) == MELOS_OK);
    melos_runtime_stats st;
    melos_runtime_get_stats(rt, &st);
    CHECK(st.rendered_frames == 0);
    CHECK(st.score_step == 0);
    CHECK(st.pending_events >= 1);
    float out[64 * 2];
    CHECK(melos_runtime_render(rt, out, 64, 0, 0, 1.0f) == MELOS_OK);
    melos_runtime_get_stats(rt, &st);
    CHECK(st.rendered_frames == 64);
    CHECK(st.score_step >= 1);
    CHECK(all_finite_bounded(out, 128));
    melos_runtime_destroy(rt);
}

static void test_pause_resume_reset(void) {
    const uint32_t rate = 8000;
    melos_runtime *rt = melos_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MELOS_PATCH_TONE, 0, 440.0f, 0.1f, 0.6f);
    melos_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MELOS_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 9;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 10;

    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    melos_runtime_set_paused(rt, 1);
    CHECK(melos_runtime_is_paused(rt));
    float out[2048 * 2];
    CHECK(melos_runtime_render(rt, out, 128, 0, 0, 1.0f) == MELOS_OK);
    CHECK(all_zero(out, 256));
    melos_runtime_set_paused(rt, 0);
    CHECK(!melos_runtime_is_paused(rt));
    /* The pre-pause event must have been discarded on resume. */
    CHECK(melos_runtime_render(rt, out, 128, 128, 0, 1.0f) == MELOS_OK);
    CHECK(all_zero(out, 256));
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    CHECK(melos_runtime_render(rt, out, 128, 256, 0, 1.0f) == MELOS_OK);
    CHECK(!all_zero(out, 256));

    /* Reset must clear active voices and future pending events. */
    memset(out, 0, sizeof(out));
    CHECK(melos_runtime_render(rt, out, 64, 384, 0, 1.0f) == MELOS_OK);
    melos_runtime_reset(rt, 99);
    CHECK(melos_runtime_render(rt, out, 256, 448, 0, 1.0f) == MELOS_OK);
    CHECK(all_zero(out, 512));
    melos_runtime_stats st;
    melos_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 0);
    CHECK(st.pending_events == 0);
    melos_runtime_destroy(rt);

    /* Reset/level start discards queued stale events and pending events. */
    rt = melos_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MELOS_PATCH_NOISE, 0, 400.0f, 0.05f, 0.8f);
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    melos_runtime_reset(rt, 5);
    CHECK(melos_runtime_render(rt, out, 256, 0, 0, 1.0f) == MELOS_OK);
    CHECK(all_zero(out, 512));
    const uint64_t base = 2000000000ull;
    ev.timestamp_ns = base + (uint64_t)(10.0 * 1e9);
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    CHECK(melos_runtime_render(rt, out, 16, 0, base, 1.0f) == MELOS_OK);
    melos_runtime_get_stats(rt, &st);
    CHECK(st.pending_events == 1);
    melos_runtime_reset(rt, 6);
    memset(out, 0, sizeof(out));
    CHECK(melos_runtime_render(rt, out, 256, 16, base, 1.0f) == MELOS_OK);
    CHECK(all_zero(out, 512));
    melos_runtime_destroy(rt);

    /* Sample-clocked score pause/resume: frozen while paused, no catch-up. */
    rt = melos_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MELOS_PATCH_TONE, MELOS_PATCH_FLAG_MUSIC, 220.0f, 0.03f, 0.4f);
    melos_layer_config layer;
    memset(&layer, 0, sizeof(layer));
    layer.patch_id = 1; layer.role = MELOS_LAYER_ARP;
    layer.step_mask = 0xffff; layer.steps = 16;
    layer.gain = 0.4f; layer.base_freq = 220.0f;
    CHECK(melos_runtime_configure_score(rt, 240.0f, 4, 8, &layer, 1) == MELOS_OK);
    CHECK(melos_runtime_render(rt, out, 1024, 0, 0, 1.0f) == MELOS_OK);
    melos_runtime_get_stats(rt, &st);
    uint64_t before = st.score_step;
    CHECK(before >= 2);
    melos_runtime_set_paused(rt, 1);
    CHECK(melos_runtime_render(rt, out, 2048, 1024, 0, 1.0f) == MELOS_OK);
    melos_runtime_get_stats(rt, &st);
    CHECK(st.score_step == before);
    melos_runtime_set_paused(rt, 0);
    CHECK(melos_runtime_render(rt, out, 1024, 3072, 0, 1.0f) == MELOS_OK);
    melos_runtime_get_stats(rt, &st);
    uint64_t delta = st.score_step - before;
    CHECK(delta >= 1 && delta <= before + 2);
    melos_runtime_destroy(rt);
}

static void test_priorities_and_limits(void) {
    melos_runtime_config cfg;
    melos_runtime_config_default(&cfg);
    cfg.max_voices = 2;
    cfg.max_music_voices = 1;
    melos_runtime *rt = melos_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MELOS_PATCH_TONE, 0, 220.0f, 1.0f, 0.2f);
    add_patch(rt, 2, MELOS_PATCH_TONE, MELOS_PATCH_FLAG_MUSIC, 220.0f, 1.0f, 0.2f);
    float out[16 * 2];
    melos_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MELOS_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 1;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 5;
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    CHECK(melos_runtime_render(rt, out, 8, 0, 0, 1.0f) == MELOS_OK);
    melos_runtime_stats st;
    melos_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 2);
    CHECK(st.dropped_voices == 0);
    ev.priority = 4;
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    CHECK(melos_runtime_render(rt, out, 8, 8, 0, 1.0f) == MELOS_OK);
    melos_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 2);
    CHECK(st.dropped_voices == 1);
    ev.priority = 6;
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    CHECK(melos_runtime_render(rt, out, 8, 16, 0, 1.0f) == MELOS_OK);
    melos_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 2);
    CHECK(st.dropped_voices == 1);
    melos_runtime_destroy(rt);

    cfg.max_voices = 4;
    cfg.max_music_voices = 1;
    rt = melos_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 2, MELOS_PATCH_TONE, MELOS_PATCH_FLAG_MUSIC, 220.0f, 1.0f, 0.2f);
    ev.patch_id = 2;
    ev.priority = 5;
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    CHECK(melos_runtime_render(rt, out, 8, 0, 0, 1.0f) == MELOS_OK);
    melos_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 1);
    CHECK(st.dropped_voices == 1);
    melos_runtime_destroy(rt);
}

static void test_queue_and_budget(void) {
    melos_runtime *rt = melos_runtime_create(NULL, 8000, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MELOS_PATCH_TONE, 0, 220.0f, 1.0f, 0.1f);
    melos_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MELOS_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 1;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 1;
    int saw_full = 0;
    for (int i = 0; i < 300; ++i) {
        if (melos_runtime_post_event(rt, &ev) == MELOS_ERR_FULL) saw_full = 1;
    }
    CHECK(saw_full);
    melos_runtime_stats st;
    melos_runtime_get_stats(rt, &st);
    CHECK(st.dropped_events >= 44);
    melos_runtime_destroy(rt);

    rt = melos_runtime_create(NULL, 8000, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MELOS_PATCH_TONE, 0, 220.0f, 1.0f, 0.1f);
    float out[8];
    const uint64_t base = 1000000000ull;
    ev.timestamp_ns = base + (uint64_t)(10.0 * 1e9);
    for (int i = 0; i < 70; ++i) {
        ev.seed = (uint32_t)(i + 1);
        CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    }
    /* 70 future events: first render drains at most 64 into pending. */
    CHECK(melos_runtime_render(rt, out, 1, 0, base, 1.0f) == MELOS_OK);
    melos_runtime_get_stats(rt, &st);
    CHECK(st.pending_events == 64);
    CHECK(melos_runtime_render(rt, NULL, 0, 1, base, 1.0f) == MELOS_OK);
    melos_runtime_get_stats(rt, &st);
    CHECK(st.pending_events == 70);
    /* Pending capacity is bounded at 128; overflow increments its counter. */
    for (int i = 0; i < 300; ++i) {
        ev.timestamp_ns = base + (uint64_t)(20.0 * 1e9);
        ev.seed = (uint32_t)(i + 1000);
        (void)melos_runtime_post_event(rt, &ev);
    }
    for (int i = 0; i < 6; ++i) {
        CHECK(melos_runtime_render(rt, out, 1, 10 + (uint64_t)i, base, 1.0f) == MELOS_OK);
    }
    melos_runtime_get_stats(rt, &st);
    CHECK(st.pending_events <= MELOS_PENDING_EVENTS);
    CHECK(st.dropped_future_events > 0);
    melos_runtime_destroy(rt);
}

static void test_parameters_effects_and_duck(void) {
    /* Parameterized variation and deterministic repeats. */
    melos_runtime_config cfg;
    melos_runtime_config_default(&cfg);
    cfg.max_voices = 8;
    melos_runtime *a = melos_runtime_create(&cfg, 8000, NULL, 0);
    melos_runtime *b = melos_runtime_create(&cfg, 8000, NULL, 0);
    melos_runtime *c = melos_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(a && b && c);
    if (!a || !b || !c) return;
    add_patch(a, 1, MELOS_PATCH_NOISE, 0, 400.0f, 0.08f, 0.5f);
    add_patch(b, 1, MELOS_PATCH_NOISE, 0, 400.0f, 0.08f, 0.5f);
    add_patch(c, 1, MELOS_PATCH_NOISE, 0, 400.0f, 0.08f, 0.5f);
    melos_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MELOS_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 42;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 10;
    ev.params[0] = -1.0f;
    ev.params[1] = 1.0f;
    ev.params[2] = 1.0f;
    CHECK(melos_runtime_post_event(a, &ev) == MELOS_OK);
    CHECK(melos_runtime_post_event(b, &ev) == MELOS_OK);
    ev.params[0] = 1.0f;
    CHECK(melos_runtime_post_event(c, &ev) == MELOS_OK);
    float oa[512 * 2], ob[512 * 2], oc[512 * 2];
    CHECK(melos_runtime_render(a, oa, 512, 0, 0, 1.0f) == MELOS_OK);
    CHECK(melos_runtime_render(b, ob, 512, 0, 0, 1.0f) == MELOS_OK);
    CHECK(melos_runtime_render(c, oc, 512, 0, 0, 1.0f) == MELOS_OK);
    CHECK(memcmp(oa, ob, sizeof(oa)) == 0);
    CHECK(memcmp(oa, oc, sizeof(oa)) != 0);
    melos_runtime_destroy(a); melos_runtime_destroy(b); melos_runtime_destroy(c);

    /* Delay on the music bus leaves a deterministic tail after the voice. */
    a = melos_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(a != NULL);
    add_patch(a, 1, MELOS_PATCH_TONE, MELOS_PATCH_FLAG_MUSIC, 330.0f, 0.01f, 0.6f);
    melos_effects_config fx;
    melos_effects_config_default(&fx);
    fx.delay_time_s = 0.02f;
    fx.delay_feedback = 0.4f;
    fx.delay_mix = 0.8f;
    fx.music_gain = 1.0f;
    fx.sfx_gain = 1.0f;
    CHECK(melos_runtime_configure_effects(a, &fx) == MELOS_OK);
    ev.patch_id = 1;
    ev.params[0] = 0.0f;
    ev.flags = 0;
    ev.priority = 10;
    CHECK(melos_runtime_post_event(a, &ev) == MELOS_OK);
    CHECK(melos_runtime_render(a, oa, 512, 0, 0, 1.0f) == MELOS_OK);
    double tail = 0.0;
    for (int i = 240; i < 500; ++i) {
        tail += (double)oa[i * 2] * oa[i * 2] + (double)oa[i * 2 + 1] * oa[i * 2 + 1];
    }
    CHECK(tail > 1e-8);
    CHECK(all_finite_bounded(oa, 1024));
    melos_runtime_destroy(a);

    /* Loud drive/limiter stays finite and bounded; duck lowers music energy. */
    a = melos_runtime_create(&cfg, 8000, NULL, 0);
    b = melos_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(a && b);
    add_patch(a, 1, MELOS_PATCH_FM_BUZZ, MELOS_PATCH_FLAG_MUSIC, 150.0f, 0.2f, 1.5f);
    add_patch(b, 1, MELOS_PATCH_FM_BUZZ, MELOS_PATCH_FLAG_MUSIC, 150.0f, 0.2f, 1.5f);
    melos_effects_config loud;
    melos_effects_config_default(&loud);
    loud.drive = 8.0f;
    loud.duck_depth = 0.75f;
    loud.duck_release_s = 0.2f;
    loud.music_gain = 1.0f;
    CHECK(melos_runtime_configure_effects(a, &loud) == MELOS_OK);
    CHECK(melos_runtime_configure_effects(b, &loud) == MELOS_OK);
    ev.patch_id = 1;
    ev.seed = 77;
    ev.velocity = 2.0f;
    ev.pitch = 1.0f;
    ev.priority = 10;
    ev.flags = 0;
    for (int i = 0; i < 12; ++i) CHECK(melos_runtime_post_event(a, &ev) == MELOS_OK);
    for (int i = 0; i < 12; ++i) {
        ev.seed = (uint32_t)(77 + i);
        CHECK(melos_runtime_post_event(b, &ev) == MELOS_OK);
    }
    CHECK(melos_runtime_render(a, oa, 64, 0, 0, 1.0f) == MELOS_OK);
    CHECK(melos_runtime_render(b, ob, 64, 0, 0, 1.0f) == MELOS_OK);
    CHECK(all_finite_bounded(oa, 128));
    melos_runtime_destroy(a); melos_runtime_destroy(b);

    /* DUCK event reduces music level relative to an unducked reference. */
    a = melos_runtime_create(&cfg, 8000, NULL, 0);
    b = melos_runtime_create(&cfg, 8000, NULL, 0);
    CHECK(a && b);
    add_patch(a, 1, MELOS_PATCH_TONE, MELOS_PATCH_FLAG_MUSIC, 220.0f, 0.15f, 0.5f);
    add_patch(b, 1, MELOS_PATCH_TONE, MELOS_PATCH_FLAG_MUSIC, 220.0f, 0.15f, 0.5f);
    melos_effects_config duckfx;
    melos_effects_config_default(&duckfx);
    duckfx.duck_depth = 0.9f;
    duckfx.duck_release_s = 0.1f;
    duckfx.music_gain = 1.0f;
    CHECK(melos_runtime_configure_effects(a, &duckfx) == MELOS_OK);
    CHECK(melos_runtime_configure_effects(b, &duckfx) == MELOS_OK);
    ev.patch_id = 1; ev.seed = 5; ev.velocity = 1.0f; ev.pitch = 1.0f; ev.priority = 5; ev.flags = 0;
    CHECK(melos_runtime_post_event(a, &ev) == MELOS_OK);
    CHECK(melos_runtime_post_event(b, &ev) == MELOS_OK);
    melos_event duck;
    memset(&duck, 0, sizeof(duck));
    duck.type = MELOS_EVENT_DUCK;
    duck.params[0] = 0.9f;
    duck.params[1] = 0.1f;
    CHECK(melos_runtime_post_event(b, &duck) == MELOS_OK);
    CHECK(melos_runtime_render(a, oa, 128, 0, 0, 1.0f) == MELOS_OK);
    CHECK(melos_runtime_render(b, ob, 128, 0, 0, 1.0f) == MELOS_OK);
    double ea = 0.0, eb = 0.0;
    for (int i = 0; i < 128; ++i) {
        ea += (double)oa[i * 2] * oa[i * 2];
        eb += (double)ob[i * 2] * ob[i * 2];
    }
    CHECK(ea > 0.0);
    CHECK(eb < ea);
    melos_runtime_destroy(a); melos_runtime_destroy(b);
}

static void test_samples_and_buses(void) {
    const uint32_t rate = 8000;
    melos_runtime *rt = melos_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    float stereo[400];
    for (int i = 0; i < 200; ++i) {
        stereo[i * 2] = 0.8f;
        stereo[i * 2 + 1] = -0.2f;
    }
    melos_sample sample;
    memset(&sample, 0, sizeof(sample));
    sample.id = 1;
    sample.samples = stereo;
    sample.frames = 200;
    sample.channels = 2;
    sample.sample_rate = rate;
    sample.loop = 1;
    sample.loop_start = 0;
    sample.loop_end = 200;
    CHECK(melos_runtime_register_sample(rt, &sample) == MELOS_OK);
    melos_patch p;
    melos_patch_default(&p);
    p.id = 1;
    p.kind = MELOS_PATCH_SAMPLE;
    p.sample_id = 1;
    p.duration_s = 0.2f;
    p.gain = 1.0f;
    p.attack_s = 0.0001f;
    p.flags = MELOS_PATCH_FLAG_MUSIC;
    CHECK(melos_runtime_register_patch(rt, &p) == MELOS_OK);
    melos_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = MELOS_EVENT_PLAY;
    ev.patch_id = 1;
    ev.seed = 1;
    ev.velocity = 1.0f;
    ev.pitch = 1.0f;
    ev.priority = 10;
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    float out[256 * 2];
    CHECK(melos_runtime_render(rt, out, 64, 0, 0, 1.0f) == MELOS_OK);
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
    CHECK(melos_runtime_render(rt, out, 256, 64, 0, 1.0f) == MELOS_OK);
    CHECK(!all_zero(out + 200, 256));
    CHECK(all_finite_bounded(out, 512));
    melos_runtime_destroy(rt);

    /* Split boundary: dry mono spatial source, stereo 2D non-spatial bus. */
    rt = melos_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MELOS_PATCH_NOISE, 0, 500.0f, 0.1f, 0.8f);
    ev.patch_id = 1;
    ev.flags = MELOS_EVENT_FLAG_SPATIAL;
    ev.position[0] = 1.0f;
    ev.position[1] = 2.0f;
    ev.position[2] = -3.0f;
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    float stereo_2d[64 * 2];
    float dry[64];
    melos_source_block info[2];
    memset(stereo_2d, 0, sizeof(stereo_2d));
    int count = melos_runtime_render_buses(rt, stereo_2d, dry, 2, info, 64, 0, 0, 1.0f);
    CHECK(count == 1);
    CHECK(all_zero(stereo_2d, 128));
    CHECK(!all_zero(dry, 64));
    CHECK(info[0].position[0] == 1.0f && info[0].position[1] == 2.0f &&
          info[0].position[2] == -3.0f);
    CHECK(info[1].gain == 0.0f);
    melos_runtime_destroy(rt);

    rt = melos_runtime_create(NULL, rate, NULL, 0);
    CHECK(rt != NULL);
    add_patch(rt, 1, MELOS_PATCH_TONE, MELOS_PATCH_FLAG_MUSIC, 220.0f, 0.1f, 0.5f);
    ev.patch_id = 1;
    ev.flags = MELOS_EVENT_FLAG_MUSIC;
    ev.position[0] = 0.0f;
    CHECK(melos_runtime_post_event(rt, &ev) == MELOS_OK);
    CHECK(melos_runtime_render_buses(rt, stereo_2d, dry, 1, info, 128, 0, 0, 1.0f) == 0);
    CHECK(!all_zero(stereo_2d, 256));
    melos_runtime_destroy(rt);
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
    if (failures) {
        fprintf(stderr, "test_melos: %d failure(s)\n", failures);
        return 1;
    }
    printf("all melos core tests passed\n");
    return 0;
}
