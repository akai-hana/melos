/* SPDX-License-Identifier: MPL-2.0 */
/* Verifies the render path performs no heap allocation or frees.
 * Built on platforms/linkers that support --wrap (see CMakeLists.txt). */
#include "melos.h"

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

static int setup_runtime(melos_runtime **out, uint32_t rate) {
    melos_runtime_config cfg;
    melos_runtime_config_default(&cfg);
    cfg.max_voices = 32;
    melos_runtime *rt = melos_runtime_create(&cfg, rate, NULL, 0);
    if (!rt) return 0;
    melos_patch p;
    melos_patch_default(&p);
    p.id = 1;
    p.kind = MELOS_PATCH_MODAL;
    p.flags = MELOS_PATCH_FLAG_MUSIC;
    p.base_freq = 220.0f;
    p.duration_s = 0.2f;
    p.gain = 0.3f;
    if (melos_runtime_register_patch(rt, &p) != MELOS_OK) return 0;
    p.id = 2;
    p.kind = MELOS_PATCH_NOISE;
    p.flags = 0;
    p.base_freq = 400.0f;
    p.duration_s = 0.08f;
    p.gain = 0.4f;
    if (melos_runtime_register_patch(rt, &p) != MELOS_OK) return 0;
    melos_layer_config layer;
    memset(&layer, 0, sizeof(layer));
    layer.patch_id = 1;
    layer.role = MELOS_LAYER_ARP;
    layer.step_mask = 0x5555;
    layer.steps = 16;
    layer.gain = 0.3f;
    layer.base_freq = 220.0f;
    if (melos_runtime_configure_score(rt, 140.0f, 4, 4, &layer, 1) != MELOS_OK)
        return 0;
    melos_effects_config fx;
    melos_effects_config_default(&fx);
    fx.delay_mix = 0.25f;
    fx.chorus_depth_s = 0.003f;
    fx.chorus_mix = 0.25f;
    fx.drive = 1.5f;
    if (melos_runtime_configure_effects(rt, &fx) != MELOS_OK) return 0;
    *out = rt;
    return 1;
}

int main(void) {
    melos_runtime *rt = NULL;
    if (!setup_runtime(&rt, 8000)) {
        fprintf(stderr, "no_alloc: setup failed\n");
        return 1;
    }
    const uint32_t rate = 8000;
    for (uint32_t i = 0; i < 16; ++i) {
        melos_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = MELOS_EVENT_PLAY;
        ev.patch_id = (i & 1u) ? 2u : 1u;
        ev.velocity = 1.0f;
        ev.pitch = 1.0f;
        ev.priority = 10;
        ev.flags = (i & 1u) ? MELOS_EVENT_FLAG_SPATIAL : 0;
        ev.position[0] = (float)(i & 3u) - 1.0f;
        ev.timestamp_ns = (i & 1u) ? 0 : (uint64_t)i * 1000000ull;
        if (melos_runtime_post_event(rt, &ev) != MELOS_OK) {
            fprintf(stderr, "no_alloc: post failed\n");
            return 1;
        }
    }
    float stereo[256 * 2];
    float dry[8 * 256];
    melos_source_block sources[8];
    float big[512 * 2];
    atomic_store_explicit(&guard_active, 1, memory_order_release);
    for (uint32_t block = 0; block < 12; ++block) {
        uint32_t frames = (block % 3u == 0) ? 256u : 128u;
        uint64_t idx = (uint64_t)block * 128u;
        uint64_t anchor = idx * 1000000000ull / rate;
        if (block & 1u) {
            memset(stereo, 0, sizeof(stereo));
            int count = melos_runtime_render_buses(rt, stereo, dry, 8,
                                                   sources, frames, idx,
                                                   anchor, 1.0f);
            if (count < 0) atomic_fetch_add(&guard_violations, 1);
        } else {
            if (melos_runtime_render(rt, stereo, frames, idx, anchor, 1.0f) !=
                MELOS_OK)
                atomic_fetch_add(&guard_violations, 1);
        }
        if (melos_runtime_render(rt, NULL, 0, idx + frames, anchor, 1.0f) !=
            MELOS_OK)
            atomic_fetch_add(&guard_violations, 1);
    }
    if (melos_runtime_render(rt, big, 512, 9999, 0, 1.0f) != MELOS_OK)
        atomic_fetch_add(&guard_violations, 1);
    atomic_store_explicit(&guard_active, 0, memory_order_release);
    int violations = atomic_load_explicit(&guard_violations,
                                          memory_order_acquire);
    for (size_t i = 0; i < sizeof(big) / sizeof(big[0]); ++i) {
        if (!isfinite(big[i])) ++violations;
    }
    melos_runtime_destroy(rt);
    if (violations != 0) {
        fprintf(stderr, "no_alloc: %d violations\n", violations);
        return 1;
    }
    printf("melos render no-allocation test passed\n");
    return 0;
}
