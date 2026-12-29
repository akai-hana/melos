/* SPDX-License-Identifier: MPL-2.0 */
/* Optional generic step sequencer. No built-in melody or instrument roles. */
#include "mel_internal.h"
#include "mel_score.h"

#include <stdlib.h>
#include <string.h>

typedef struct mel_score_state {
    mel_runtime *runtime;
    float bpm;
    uint32_t beats_per_bar;
    uint32_t steps_per_beat;
    uint32_t steps_per_bar;
    double step_frames;
    double frames;
    uint64_t next_step;
    int started;
    uint32_t track_count;
    mel_score_track tracks[MEL_MAX_TRACKS];
    mel_step_callback callback;
    void *callback_user;
} mel_score_state;

static uint32_t default_pattern_steps(void) {
    return MEL_MAX_STEPS < 16u ? MEL_MAX_STEPS : 16u;
}

void mel_score_config_default(mel_score_config *config) {
    if (!config) return;
    memset(config, 0, sizeof(*config));
    config->bpm = 120.0f;
    config->beats_per_bar = 4;
    config->steps_per_beat = 4;
}

static int validate_step(const mel_runtime *runtime,
                         const mel_score_step *step) {
    if (step->patch_id == 0) return MEL_OK;
    if (!mel_find_patch_const(runtime, step->patch_id)) return MEL_ERR_INVALID;
    if (step->bus >= MEL_BUS_COUNT) return MEL_ERR_INVALID;
    if (!mel_event_flags_valid(step->flags)) return MEL_ERR_INVALID;
    return MEL_OK;
}

static const mel_score_step *select_track_pattern(const mel_score_track *track,
                                                  uint64_t bar,
                                                  uint32_t *steps_out) {
    if (track->pattern_b_steps > 0 && track->pattern_b_every_bars > 0 &&
        ((bar / (uint64_t)track->pattern_b_every_bars) & 1u) != 0u) {
        *steps_out = track->pattern_b_steps;
        return track->pattern_b;
    }
    *steps_out = track->pattern_a_steps
        ? track->pattern_a_steps : default_pattern_steps();
    return track->pattern_a;
}

static void emit_step(mel_score_state *state, mel_render_ctx *ctx,
                      uint64_t step) {
    const uint64_t bar = step / state->steps_per_bar;
    const uint32_t step_in_bar = (uint32_t)(step % state->steps_per_bar);
    for (uint32_t ti = 0; ti < state->track_count; ++ti) {
        const mel_score_track *track = &state->tracks[ti];
        uint32_t steps = 0;
        const mel_score_step *pattern =
            select_track_pattern(track, bar, &steps);
        const uint32_t index = (uint32_t)(step % steps);
        const mel_score_step *s = &pattern[index];
        if (s->patch_id == 0) continue;
        mel_event event;
        mel_event_init_play(&event, s->patch_id, s->velocity, s->pitch,
                            s->priority, s->bus, s->flags,
                            mel_hash_u32(state->runtime->seed ^
                                         (uint32_t)(step * 2246822519u) ^
                                         (ti * 3266489917u) ^ s->patch_id),
                            0);
        mel_event_set_modulation(&event, s->brightness_delta, s->decay_scale,
                                 s->gain_scale);
        mel_internal_trigger_event(state->runtime, ctx, &event);
    }
    if (state->callback)
        state->callback(state->callback_user, step, (uint32_t)bar, step_in_bar);
    state->next_step++;
    mel_internal_note_score_step(state->runtime);
}

static void score_frame(void *user, mel_runtime *runtime, mel_render_ctx *ctx,
                        uint64_t abs_frame, float dt, int paused) {
    (void)runtime;
    (void)abs_frame;
    (void)dt;
    if (paused) return;
    mel_score_state *state = (mel_score_state *)user;
    if (!state->started) {
        emit_step(state, ctx, state->next_step);
        state->started = 1;
        state->frames = 0.0;
    } else if (state->frames >= state->step_frames) {
        state->frames -= state->step_frames;
        emit_step(state, ctx, state->next_step);
    }
    state->frames += 1.0;
}

static void score_reset(void *user, mel_runtime *runtime) {
    (void)runtime;
    mel_score_state *state = (mel_score_state *)user;
    state->frames = 0.0;
    state->next_step = 0;
    state->started = 0;
}

static void score_free(void *user) {
    free(user);
}

int mel_score_attach(mel_runtime *runtime, const mel_score_config *config) {
    if (!runtime) return MEL_ERR_INVALID;
    if (!config) {
        mel_internal_set_render_hook(runtime, NULL, NULL, NULL, NULL);
        return MEL_OK;
    }
    if (!mel_isfinite(config->bpm) || config->bpm < 20.0f ||
        config->bpm > 400.0f ||
        config->beats_per_bar == 0 || config->beats_per_bar > 16 ||
        config->steps_per_beat == 0 || config->steps_per_beat > 16 ||
        config->track_count > MEL_MAX_TRACKS ||
        (config->track_count > 0 && !config->tracks))
        return MEL_ERR_INVALID;
    for (uint32_t ti = 0; ti < config->track_count; ++ti) {
        const mel_score_track *track = &config->tracks[ti];
        if (track->pattern_a_steps > MEL_MAX_STEPS ||
            track->pattern_b_steps > MEL_MAX_STEPS)
            return MEL_ERR_INVALID;
        const uint32_t a_len = track->pattern_a_steps
            ? track->pattern_a_steps : default_pattern_steps();
        for (uint32_t i = 0; i < a_len; ++i) {
            if (validate_step(runtime, &track->pattern_a[i]) != MEL_OK)
                return MEL_ERR_INVALID;
        }
        for (uint32_t i = 0; i < track->pattern_b_steps; ++i) {
            if (validate_step(runtime, &track->pattern_b[i]) != MEL_OK)
                return MEL_ERR_INVALID;
        }
    }
    mel_score_state *state = (mel_score_state *)calloc(1, sizeof(*state));
    if (!state) return MEL_ERR_FULL;
    state->runtime = runtime;
    state->bpm = config->bpm;
    state->beats_per_bar = config->beats_per_bar;
    state->steps_per_beat = config->steps_per_beat;
    state->steps_per_bar = config->beats_per_bar * config->steps_per_beat;
    state->step_frames = ((double)runtime->sample_rate * 60.0) /
                         ((double)config->bpm *
                          (double)config->steps_per_beat);
    if (state->step_frames < 16.0) state->step_frames = 16.0;
    state->track_count = config->track_count;
    if (config->track_count > 0)
        memcpy(state->tracks, config->tracks,
               (size_t)config->track_count * sizeof(state->tracks[0]));
    state->callback = config->step_callback;
    state->callback_user = config->step_user;
    mel_internal_set_render_hook(runtime, score_frame, score_reset, score_free,
                                 state);
    return MEL_OK;
}

void mel_score_detach(mel_runtime *runtime) {
    if (!runtime) return;
    mel_internal_set_render_hook(runtime, NULL, NULL, NULL, NULL);
}
