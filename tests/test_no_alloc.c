/* SPDX-License-Identifier: MPL-2.0 */
/* Verifies render paths (core and any enabled optional modules) never
 * allocate or free. Built on platforms/linkers that support --wrap. */
#include "mel.h"
#ifdef MEL_TEST_WITH_SCORE
#include "mel_score.h"
#endif
#ifdef MEL_TEST_WITH_EFFECTS
#include "mel_effects.h"
#endif

#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Atomic int guard_active = 0;
static _Atomic int guard_violations = 0;

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *ptr, size_t size);
void __real_free(void *ptr);

void *__wrap_malloc(size_t size) {
    if (atomic_load_explicit(&guard_active, memory_order_relaxed)) {
        atomic_fetch_add_explicit(&guard_violations, 1, memory_order_relaxed);
        return NULL;
    }
    return __real_malloc(size);
}
void *__wrap_calloc(size_t count, size_t size) {
    if (atomic_load_explicit(&guard_active, memory_order_relaxed)) {
        atomic_fetch_add_explicit(&guard_violations, 1, memory_order_relaxed);
        return NULL;
    }
    return __real_calloc(count, size);
}
void *__wrap_realloc(void *ptr, size_t size) {
    if (atomic_load_explicit(&guard_active, memory_order_relaxed)) {
        atomic_fetch_add_explicit(&guard_violations, 1, memory_order_relaxed);
        return NULL;
    }
    return __real_realloc(ptr, size);
}
void __wrap_free(void *ptr) {
    if (atomic_load_explicit(&guard_active, memory_order_relaxed))
        atomic_fetch_add_explicit(&guard_violations, 1, memory_order_relaxed);
    __real_free(ptr);
}

static int setup(mel_runtime **out_rt
#ifdef MEL_TEST_WITH_EFFECTS
                 , mel_effects **out_fx
#endif
) {
    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    cfg.sample_rate = 8000;
    cfg.max_voices = 16;
    cfg.master_gain = 0.8f;
    mel_runtime *rt = mel_runtime_create(&cfg, NULL, 0);
    if (!rt) return 0;
    mel_patch p;
    mel_patch_init(&p, 1, MEL_PATCH_MODAL);
    p.base_freq = 220.0f; p.duration_s = 0.2f; p.gain = 0.3f;
    if (mel_runtime_register_patch(rt, &p) != MEL_OK) return 0;
    mel_patch_init(&p, 2, MEL_PATCH_NOISE);
    p.base_freq = 400.0f; p.duration_s = 0.08f; p.gain = 0.4f;
    p.params.modal.partial_count = 2;
    p.flags = MEL_PATCH_FLAG_SPATIAL;
    if (mel_runtime_register_patch(rt, &p) != MEL_OK) return 0;

#ifdef MEL_TEST_WITH_SCORE
    mel_score_track track;
    memset(&track, 0, sizeof(track));
    track.pattern_a_steps = 8;
    for (uint32_t i = 0; i < 8; i += 2) {
        track.pattern_a[i].patch_id = 1;
        track.pattern_a[i].velocity = 0.5f;
        track.pattern_a[i].pitch = 1.0f;
        track.pattern_a[i].decay_scale = 1.0f;
        track.pattern_a[i].gain_scale = 1.0f;
    }
    track.pattern_b_steps = 4;
    track.pattern_b_every_bars = 1;
    track.pattern_b[1].patch_id = 2;
    track.pattern_b[1].velocity = 0.4f;
    track.pattern_b[1].pitch = 1.0f;
    track.pattern_b[1].flags = MEL_EVENT_FLAG_SPATIAL;
    track.pattern_b[1].decay_scale = 1.0f;
    track.pattern_b[1].gain_scale = 1.0f;
    mel_score_config scfg;
    mel_score_config_default(&scfg);
    scfg.bpm = 140.0f;
    scfg.beats_per_bar = 4;
    scfg.steps_per_beat = 4;
    scfg.tracks = &track;
    scfg.track_count = 1;
    if (mel_score_attach(rt, &scfg) != MEL_OK) return 0;
#endif

#ifdef MEL_TEST_WITH_EFFECTS
    mel_effects *fx = mel_effects_create(8000, NULL, 0);
    if (!fx) return 0;
    mel_effects_config fxcfg;
    mel_effects_config_default(&fxcfg);
    fxcfg.delay_mix = 0.25f;
    fxcfg.chorus_depth_s = 0.003f;
    fxcfg.chorus_mix = 0.25f;
    fxcfg.drive = 1.5f;
    fxcfg.compressor_threshold = 0.2f;
    fxcfg.duck_depth = 0.5f;
    if (mel_effects_configure(fx, &fxcfg) != MEL_OK) return 0;
    if (mel_effects_attach(fx, rt) != MEL_OK) return 0;
    *out_fx = fx;
#endif
    *out_rt = rt;
    return 1;
}

int main(void) {
    mel_runtime *rt = NULL;
#ifdef MEL_TEST_WITH_EFFECTS
    mel_effects *fx = NULL;
    if (!setup(&rt, &fx)) {
#else
    if (!setup(&rt)) {
#endif
        fprintf(stderr, "no_alloc: setup failed\n");
        return 1;
    }
    const uint32_t rate = 8000;
    for (uint32_t i = 0; i < 16; ++i) {
        mel_event ev;
        mel_event_init_play(&ev, (i & 1u) ? 2u : 1u, 1.0f, 1.0f, 10,
                            (i & 1u) ? 1u : 0u,
                            (i & 1u) ? MEL_EVENT_FLAG_SPATIAL : 0u,
                            i + 1u, (i & 1u) ? 0 : (uint64_t)i * 1000000ull);
        ev.position[0] = (float)(i & 3u) - 1.0f;
        mel_event_set_modulation(&ev, 0.1f, 1.0f, 1.0f);
        if (mel_runtime_post_event(rt, &ev) != MEL_OK) {
            fprintf(stderr, "no_alloc: post failed\n");
            return 1;
        }
    }
    float stereo[256 * 2];
    float dry[8 * 512];
    mel_source_block sources[8];
    float big[512 * 2];
    atomic_store_explicit(&guard_active, 1, memory_order_release);
    for (uint32_t block = 0; block < 12; ++block) {
        uint32_t frames = (block % 3u == 0) ? 256u : 128u;
        uint64_t idx = (uint64_t)block * 128u;
        uint64_t anchor = idx * 1000000000ull / rate;
        if (block & 1u) {
            memset(stereo, 0, sizeof(stereo));
            int count = mel_runtime_render_buses(rt, stereo, dry, 8, sources,
                                                 frames, idx, anchor);
            if (count < 0) atomic_fetch_add(&guard_violations, 1);
        } else {
            if (mel_runtime_render(rt, stereo, frames, idx, anchor) != MEL_OK)
                atomic_fetch_add(&guard_violations, 1);
        }
        if (mel_runtime_render(rt, NULL, 0, idx + frames, anchor) != MEL_OK)
            atomic_fetch_add(&guard_violations, 1);
        mel_runtime_set_control(rt, 1, (float)(block & 7u) / 7.0f);
    }
    if (mel_runtime_render(rt, big, 512, 9999, 0) != MEL_OK)
        atomic_fetch_add(&guard_violations, 1);
    if (mel_runtime_render_buses(rt, big, dry, 8, sources, 512, 10511, 0) !=
        MEL_OK)
        atomic_fetch_add(&guard_violations, 1);
    atomic_store_explicit(&guard_active, 0, memory_order_release);
    int violations = atomic_load_explicit(&guard_violations,
                                          memory_order_acquire);
    for (size_t i = 0; i < sizeof(big) / sizeof(big[0]); ++i)
        if (!isfinite(big[i])) ++violations;
    for (size_t i = 0; i < sizeof(stereo) / sizeof(stereo[0]); ++i)
        if (!isfinite(stereo[i])) ++violations;
#ifdef MEL_TEST_WITH_EFFECTS
    mel_effects_destroy(fx);
#endif
    mel_runtime_destroy(rt);
    if (violations != 0) {
        fprintf(stderr, "no_alloc: %d violations\n", violations);
        return 1;
    }
    printf("test_no_alloc: ok\n");
    return 0;
}
