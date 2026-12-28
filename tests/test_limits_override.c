/* SPDX-License-Identifier: MPL-2.0 */
#include "mel.h"
#ifdef MEL_TEST_WITH_SCORE
#include "mel_score.h"
#endif

#include <stdio.h>
#include <string.h>

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

int main(void) {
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

    mel_runtime_config cfg;
    mel_runtime_config_default(&cfg);
    CHECK(cfg.max_voices == (MEL_MAX_VOICES < MEL_DEFAULT_MAX_VOICES
                             ? MEL_MAX_VOICES : MEL_DEFAULT_MAX_VOICES));
    CHECK(cfg.max_voices == 4u);
    cfg.max_voices = MEL_MAX_VOICES + 1u;
    char err[64];
    CHECK(mel_runtime_create(&cfg, err, sizeof(err)) == NULL);
    CHECK(strcmp(err, "mel: invalid config: max_voices") == 0);
    mel_runtime_config_default(&cfg);
    cfg.max_voices = 0;
    mel_runtime *rt = mel_runtime_create(&cfg, err, sizeof(err));
    CHECK(rt != NULL && mel_runtime_max_voices(rt) == MEL_MAX_VOICES);
    mel_runtime_destroy(rt);

    mel_runtime_config_default(&cfg);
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
    cfg.max_voices = 0;
    rt = mel_runtime_create(&cfg, err, sizeof(err));
    CHECK(rt != NULL && mel_runtime_max_voices(rt) == MEL_MAX_VOICES);

    mel_patch p;
    mel_patch_init(&p, 1, MEL_PATCH_MODAL);
    p.params.modal.partial_count = MEL_MAX_PARTIALS + 1u;
    CHECK(mel_patch_validate(&p) == MEL_ERR_INVALID);
    p.params.modal.partial_count = MEL_MAX_PARTIALS;
    CHECK(mel_patch_validate(&p) == MEL_OK);
    for (uint32_t i = 0; i < MEL_MAX_PATCHES; ++i) {
        mel_patch_init(&p, i + 1u, MEL_PATCH_TONE);
        CHECK(mel_runtime_register_patch(rt, &p) == MEL_OK);
    }
    mel_patch_init(&p, MEL_MAX_PATCHES + 1u, MEL_PATCH_TONE);
    CHECK(mel_runtime_register_patch(rt, &p) == MEL_ERR_FULL);
    mel_patch_init(&p, 1, MEL_PATCH_TONE);
    CHECK(mel_runtime_register_patch(rt, &p) == MEL_OK);

    float data[4] = {1, 1, 1, 1};
    mel_sample s;
    memset(&s, 0, sizeof(s));
    s.samples = data; s.frames = 4; s.channels = 1; s.sample_rate = 16000;
    for (uint32_t i = 0; i < MEL_MAX_SAMPLES; ++i) {
        s.id = i + 1u;
        CHECK(mel_runtime_register_sample(rt, &s) == MEL_OK);
    }
    s.id = MEL_MAX_SAMPLES + 1u;
    CHECK(mel_runtime_register_sample(rt, &s) == MEL_ERR_FULL);

    mel_event ev;
    mel_event_init(&ev, 1);
    for (uint32_t i = 0; i < MEL_EVENT_QUEUE_CAPACITY; ++i)
        CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    CHECK(mel_runtime_post_event(rt, &ev) == MEL_ERR_FULL);
    mel_runtime_destroy(rt);

    rt = mel_runtime_create(&cfg, err, sizeof(err));
    CHECK(rt != NULL);
    mel_patch_init(&p, 1, MEL_PATCH_TONE);
    CHECK(mel_runtime_register_patch(rt, &p) == MEL_OK);
    mel_event_init_play(&ev, 1, 1, 1, 0, 0, 0, 0, UINT64_MAX);
    for (uint32_t i = 0; i < MEL_PENDING_EVENTS + 2u; ++i)
        CHECK(mel_runtime_post_event(rt, &ev) == MEL_OK);
    for (uint32_t i = 0; i < 4; ++i)
        CHECK(mel_runtime_render(rt, NULL, 0, 0, 1000000000ull) == MEL_OK);
    mel_runtime_stats st;
    mel_runtime_get_stats(rt, &st);
    CHECK(st.pending_events == MEL_PENDING_EVENTS);
    CHECK(st.dropped_future_events == 2u);
    mel_runtime_destroy(rt);

#ifdef MEL_TEST_WITH_SCORE
    mel_score_track tracks[MEL_MAX_TRACKS + 1u];
    memset(tracks, 0, sizeof(tracks));
    mel_score_config scfg;
    mel_score_config_default(&scfg);
    scfg.tracks = tracks;
    scfg.track_count = MEL_MAX_TRACKS + 1u;
    rt = mel_runtime_create(NULL, err, sizeof(err));
    CHECK(rt != NULL);
    CHECK(mel_score_attach(rt, &scfg) == MEL_ERR_INVALID);
    scfg.track_count = 1;
    tracks[0].pattern_a_steps = MEL_MAX_STEPS + 1u;
    CHECK(mel_score_attach(rt, &scfg) == MEL_ERR_INVALID);
    tracks[0].pattern_a_steps = MEL_MAX_STEPS;
    CHECK(mel_score_attach(rt, &scfg) == MEL_OK);
    mel_runtime_destroy(rt);
#endif

    printf("test_limits_override: ok\n");
    return 0;
}
