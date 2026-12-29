/* SPDX-License-Identifier: MPL-2.0 */
#include "mel.h"
#include "test_helpers.h"
#include "test_mel_common.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int test_timing_events(void) {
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

int test_determinism_partition(void) {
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
