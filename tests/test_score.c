/* SPDX-License-Identifier: MPL-2.0 */
#include "mel.h"
#include "mel_score.h"

#include <stdio.h>
#include <string.h>

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

typedef struct cb_state {
    int calls;
    uint64_t step;
    uint32_t bar;
    uint32_t in_bar;
} cb_state;

static void step_cb(void *user, uint64_t step, uint32_t bar,
                    uint32_t step_in_bar) {
    cb_state *s = (cb_state *)user;
    s->calls++;
    s->step = step;
    s->bar = bar;
    s->in_bar = step_in_bar;
}

static void fill_step(mel_score_step *s, uint32_t patch, uint32_t bus,
                      uint32_t flags, int32_t priority, float vel,
                      float pitch) {
    memset(s, 0, sizeof(*s));
    s->patch_id = patch;
    s->bus = bus;
    s->flags = flags;
    s->priority = priority;
    s->velocity = vel;
    s->pitch = pitch;
    s->brightness_delta = 0.1f;
    s->decay_scale = 1.0f;
    s->gain_scale = 1.0f;
}

static int test_config_validation(void) {
    mel_score_config cfg;
    mel_score_config_default(&cfg);
    CHECK(cfg.bpm == 120.0f && cfg.beats_per_bar == 4 &&
          cfg.steps_per_beat == 4);
    mel_score_config_default(NULL);

    mel_runtime_config rcfg;
    mel_runtime_config_default(&rcfg);
    mel_runtime *rt = mel_runtime_create(&rcfg, NULL, 0);
    CHECK(rt != NULL);
    mel_patch p;
    mel_patch_init(&p, 1, MEL_PATCH_TONE);
    CHECK(mel_runtime_register_patch(rt, &p) == MEL_OK);

    CHECK(mel_score_attach(NULL, &cfg) == MEL_ERR_INVALID);
    CHECK(mel_score_attach(rt, NULL) == MEL_OK);
    mel_score_detach(NULL);

    cfg.bpm = 19.0f;
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);
    mel_score_config_default(&cfg);
    cfg.bpm = 401.0f;
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);
    mel_score_config_default(&cfg);
    cfg.beats_per_bar = 0;
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);
    cfg.beats_per_bar = 17;
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);
    mel_score_config_default(&cfg);
    cfg.steps_per_beat = 0;
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);
    cfg.steps_per_beat = 17;
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);
    mel_score_config_default(&cfg);
    cfg.track_count = MEL_MAX_TRACKS + 1;
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);
    cfg.track_count = 1;
    cfg.tracks = NULL;
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);

    mel_score_track tracks[MEL_MAX_TRACKS + 1];
    memset(tracks, 0, sizeof(tracks));
    mel_score_config_default(&cfg);
    cfg.tracks = tracks;
    cfg.track_count = 1;
    tracks[0].pattern_a_steps = MEL_MAX_STEPS + 1;
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);
    tracks[0].pattern_a_steps = 1;
    fill_step(&tracks[0].pattern_a[0], 99, 0, 0, 0, 1, 1);
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);
    fill_step(&tracks[0].pattern_a[0], 1, MEL_BUS_COUNT, 0, 0, 1, 1);
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);
    fill_step(&tracks[0].pattern_a[0], 1, 0, 0x80u, 0, 1, 1);
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);
    fill_step(&tracks[0].pattern_a[0], 1, 0, 0, 0, 1, 1);
    CHECK(mel_score_attach(rt, &cfg) == MEL_OK);
    mel_score_detach(rt);

    /* Attach is all-or-nothing: an invalid replacement keeps working state. */
    mel_score_attach(rt, &cfg);
    cfg.bpm = 1.0f;
    CHECK(mel_score_attach(rt, &cfg) == MEL_ERR_INVALID);
    cb_state cs;
    memset(&cs, 0, sizeof(cs));
    cfg.bpm = 120.0f;
    cfg.step_callback = step_cb;
    cfg.step_user = &cs;
    CHECK(mel_score_attach(rt, &cfg) == MEL_OK);
    float out[16 * 2];
    CHECK(mel_runtime_render(rt, out, 1, 0, 0) == MEL_OK);
    CHECK(cs.calls == 1);
    /* The failed attach above did not detach or corrupt the prior hook. */
    mel_runtime_destroy(rt);
    return 0;
}

static int test_patterns_bars_and_callback(void) {
    mel_runtime_config rcfg;
    mel_runtime_config_default(&rcfg);
    rcfg.max_voices = 16;
    rcfg.master_gain = 0.0f;
    mel_runtime *rt = mel_runtime_create(&rcfg, NULL, 0);
    CHECK(rt != NULL);
    mel_patch p;
    mel_patch_init(&p, 1, MEL_PATCH_TONE);
    p.duration_s = 2.0f; p.gain = 0.1f; p.attack_s = 0.0f;
    CHECK(mel_runtime_register_patch(rt, &p) == MEL_OK);
    mel_patch_init(&p, 2, MEL_PATCH_FM);
    p.duration_s = 2.0f; p.gain = 0.1f; p.attack_s = 0.0f;
    CHECK(mel_runtime_register_patch(rt, &p) == MEL_OK);

    mel_score_track tracks[2];
    memset(tracks, 0, sizeof(tracks));
    fill_step(&tracks[0].pattern_a[0], 1, 0, 0, 0, 0.8f, 1.0f);
    /* step 1 rest */
    fill_step(&tracks[0].pattern_a[2], 2, 1, 0, 2, 0.7f, 1.2f);
    fill_step(&tracks[0].pattern_a[3], 1, 0, MEL_EVENT_FLAG_HIGH_PRIORITY,
              1, 0.6f, 0.8f);
    tracks[0].pattern_a_steps = 4;
    fill_step(&tracks[1].pattern_a[0], 1, 0, 0, 0, 0.5f, 1.0f);
    fill_step(&tracks[1].pattern_a[1], 2, 1, MEL_EVENT_FLAG_SPATIAL,
              -1, 0.4f, 1.1f);
    tracks[1].pattern_a_steps = 2;
    fill_step(&tracks[1].pattern_b[0], 2, 1, 0, 0, 0.9f, 1.0f);
    tracks[1].pattern_b_steps = 1;
    tracks[1].pattern_b_every_bars = 1;

    cb_state cs;
    memset(&cs, 0, sizeof(cs));
    mel_score_config cfg;
    mel_score_config_default(&cfg);
    cfg.bpm = 400.0f; /* 16 steps/s; 3000 samples per step at 48 kHz */
    cfg.beats_per_bar = 1;
    cfg.steps_per_beat = 4; /* 4 steps per bar => 12000 samples/bar */
    cfg.tracks = tracks;
    cfg.track_count = 2;
    cfg.step_callback = step_cb;
    cfg.step_user = &cs;
    CHECK(mel_score_attach(rt, &cfg) == MEL_OK);

    float out[7000 * 2];
    mel_runtime_stats st;
    /* step 0: A patch1 + B patch1 */
    CHECK(mel_runtime_render(rt, out, 1, 0, 0) == MEL_OK);
    CHECK(cs.calls == 1 && cs.step == 0 && cs.bar == 0 && cs.in_bar == 0);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 2 && st.score_steps == 1);
    mel_voice_info info;
    CHECK(mel_runtime_get_voice_info(rt, 0, &info) == MEL_OK);
    CHECK(info.active && info.patch_id == 1);

    /* Step period is 1800 samples at 400 BPM and 4 steps/beat. */
    CHECK(mel_runtime_render(rt, out, 1799, 1, 0) == MEL_OK);
    CHECK(cs.calls == 1);
    CHECK(mel_runtime_render(rt, out, 1, 1800, 0) == MEL_OK);
    CHECK(cs.calls == 2 && cs.step == 1 && cs.in_bar == 1);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 3); /* only B triggers at step 1 */
    CHECK(mel_runtime_get_voice_info(rt, 2, &info) == MEL_OK);
    CHECK(info.active && info.patch_id == 2 && info.bus == 1 &&
          info.flags == MEL_EVENT_FLAG_SPATIAL);

    /* Advance three more steps to bar 1 step 4; B alternates to pattern B. */
    CHECK(mel_runtime_render(rt, out, 5400, 1801, 0) == MEL_OK);
    CHECK(cs.calls == 5 && cs.step == 4 && cs.bar == 1 && cs.in_bar == 0);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.active_voices == 9); /* prior 3 + steps 2(2) + 3(2) + bar1(2) */
    /* Step 4 triggers A patch1 and B pattern-B patch2. */
    int found_p2 = 0;
    for (uint32_t i = 0; i < 16; ++i) {
        mel_runtime_get_voice_info(rt, i, &info);
        if (info.active && info.patch_id == 2 && info.bus == 1 &&
            info.flags == 0 && info.priority == 0)
            found_p2 = 1;
    }
    CHECK(found_p2);

    /* Pause freezes clock/callback; resume continues without catch-up. */
    uint64_t steps_before = st.score_steps;
    int calls_before = cs.calls;
    mel_runtime_set_paused(rt, 1);
    CHECK(mel_runtime_render(rt, out, 7000, 7200, 0) == MEL_OK);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.score_steps == steps_before);
    CHECK(cs.calls == calls_before);
    mel_runtime_set_paused(rt, 0);
    CHECK(mel_runtime_render(rt, out, 1799, 14200, 0) == MEL_OK);
    CHECK(cs.calls == calls_before);
    CHECK(mel_runtime_render(rt, out, 1, 15999, 0) == MEL_OK);
    CHECK(cs.calls == calls_before + 1 && cs.step == 5);
    mel_runtime_get_stats(rt, &st);
    CHECK(st.score_steps == steps_before + 1);

    /* Reset restarts score at step 0 and clears voices. */
    mel_runtime_reset(rt, 0);
    CHECK(mel_runtime_render(rt, out, 1, 30000, 0) == MEL_OK);
    CHECK(cs.calls == calls_before + 2 && cs.step == 0 && cs.bar == 0);

    mel_score_detach(rt);
    int calls_after_detach = cs.calls;
    CHECK(mel_runtime_render(rt, out, 4000, 30001, 0) == MEL_OK);
    CHECK(cs.calls == calls_after_detach);
    mel_runtime_destroy(rt);
    return 0;
}

static int test_callback_only_and_reconfigure(void) {
    mel_runtime_config rcfg;
    mel_runtime_config_default(&rcfg);
    mel_runtime *rt = mel_runtime_create(&rcfg, NULL, 0);
    CHECK(rt != NULL);
    cb_state cs;
    memset(&cs, 0, sizeof(cs));
    mel_score_config cfg;
    mel_score_config_default(&cfg);
    cfg.bpm = 400.0f; /* 450 samples/step at 48 kHz and 16 steps/beat */
    cfg.beats_per_bar = 1;
    cfg.steps_per_beat = 16;
    cfg.step_callback = step_cb;
    cfg.step_user = &cs;
    CHECK(mel_score_attach(rt, &cfg) == MEL_OK);
    float out[512 * 2];
    CHECK(mel_runtime_render(rt, out, 1, 0, 0) == MEL_OK);
    CHECK(cs.calls == 1 && cs.step == 0);
    CHECK(mel_runtime_render(rt, out, 449, 1, 0) == MEL_OK);
    CHECK(cs.calls == 1);
    CHECK(mel_runtime_render(rt, out, 1, 450, 0) == MEL_OK);
    CHECK(cs.calls == 2);

    /* Reattach resets step sequence to 0. */
    memset(&cs, 0, sizeof(cs));
    CHECK(mel_score_attach(rt, &cfg) == MEL_OK);
    CHECK(mel_runtime_render(rt, out, 1, 0, 0) == MEL_OK);
    CHECK(cs.calls == 1 && cs.step == 0);
    mel_runtime_destroy(rt);
    return 0;
}

int main(void) {
    if (test_config_validation()) return 1;
    if (test_patterns_bars_and_callback()) return 1;
    if (test_callback_only_and_reconfigure()) return 1;
    printf("test_score: ok\n");
    return 0;
}
