/* SPDX-License-Identifier: MPL-2.0 */
/* Runtime ownership, setup, registration, controls, lifecycle, diagnostics. */
#include "mel_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_error(char *err, size_t err_cap, const char *message) {
    if (err && err_cap) {
        if (message) snprintf(err, err_cap, "%s", message);
        else err[0] = '\0';
    }
}

static void free_hook_state(mel_runtime *runtime) {
    if (runtime->hook_free) {
        mel_free_hook_fn fn = runtime->hook_free;
        void *user = runtime->hook_user;
        runtime->hook_free = NULL;
        runtime->hook_user = NULL;
        fn(user);
    }
}

mel_runtime *mel_runtime_create(const mel_runtime_config *config, char *err,
                                size_t err_cap) {
    if (err && err_cap) err[0] = '\0';
    mel_runtime_config defaults;
    if (!config) {
        mel_runtime_config_default(&defaults);
        config = &defaults;
    }

    uint32_t sample_rate = config->sample_rate ? config->sample_rate
                                               : MEL_DEFAULT_SAMPLE_RATE;
    if (sample_rate < MEL_SAMPLE_RATE_MIN ||
        sample_rate > MEL_SAMPLE_RATE_MAX) {
        set_error(err, err_cap, "mel: invalid config: sample_rate");
        return NULL;
    }

    uint32_t max_voices = config->max_voices;
    if (max_voices == 0) {
        max_voices = MEL_MAX_VOICES < MEL_DEFAULT_MAX_VOICES
            ? MEL_MAX_VOICES : MEL_DEFAULT_MAX_VOICES;
    }
    if (max_voices > MEL_MAX_VOICES) {
        set_error(err, err_cap, "mel: invalid config: max_voices");
        return NULL;
    }

    if (!mel_isfinite(config->master_gain) ||
        config->master_gain < 0.0f || config->master_gain > 8.0f) {
        set_error(err, err_cap, "mel: invalid config: master_gain");
        return NULL;
    }
    float smoothing = config->control_smoothing_s;
    if (smoothing == 0.0f) smoothing = MEL_DEFAULT_CONTROL_SMOOTHING_S;
    if (!mel_isfinite(smoothing) || smoothing < 0.0f) {
        set_error(err, err_cap, "mel: invalid config: control_smoothing_s");
        return NULL;
    }

    mel_runtime *runtime = (mel_runtime *)calloc(1, sizeof(*runtime));
    if (!runtime) {
        set_error(err, err_cap, "mel: out of memory");
        return NULL;
    }
    runtime->max_voices = max_voices;
    runtime->sample_rate = sample_rate;
    runtime->seed = config->seed ? config->seed : 1u;
    runtime->master_gain = config->master_gain;
    runtime->control_smoothing_s = smoothing;
    runtime->master_smooth = config->master_gain;
    runtime->local_generation = 1u;
    runtime->local_epoch = 1u;

    for (uint32_t i = 0; i < MEL_MAX_VOICES; ++i)
        runtime->voices[i].block_source = -1;
    for (uint32_t c = 0; c < MEL_CONTROL_COUNT; ++c) {
        const float initial = c == MEL_CONTROL_MASTER_GAIN
            ? config->master_gain : 0.0f;
        runtime->controls[c] = initial;
        runtime->control_target[c] = initial;
        atomic_init(&runtime->control_bits[c], mel_float_bits(initial));
    }
    atomic_init(&runtime->active_voice_count, 0);
    atomic_init(&runtime->event_tail, 0);
    atomic_init(&runtime->event_head, 0);
    atomic_init(&runtime->pending_event_count, 0);
    atomic_init(&runtime->pause_state, mel_pause_pack(1u, 0));
    atomic_init(&runtime->generation, 1u);
    atomic_init(&runtime->reset_seed, runtime->seed);
    atomic_init(&runtime->dropped_events, 0);
    atomic_init(&runtime->rendered_frames, 0);
    atomic_init(&runtime->score_steps, 0);
    atomic_init(&runtime->dropped_voices, 0);
    atomic_init(&runtime->dropped_future_events, 0);
    mel_internal_init_diagnostics(runtime);
    return runtime;
}

void mel_runtime_destroy(mel_runtime *runtime) {
    if (!runtime) return;
    free_hook_state(runtime);
    free(runtime);
}

uint32_t mel_runtime_sample_rate(const mel_runtime *runtime) {
    return runtime ? runtime->sample_rate : 0u;
}

uint32_t mel_runtime_max_voices(const mel_runtime *runtime) {
    return runtime ? runtime->max_voices : 0u;
}

int mel_runtime_register_patch(mel_runtime *runtime, const mel_patch *patch) {
    if (!runtime || !patch) return MEL_ERR_INVALID;
    if (mel_patch_validate(patch) != MEL_OK) return MEL_ERR_INVALID;
    mel_patch *slot = mel_find_patch(runtime, patch->id);
    if (!slot) {
        if (runtime->patch_count >= MEL_PATCH_SLOTS) return MEL_ERR_FULL;
        slot = &runtime->patches[runtime->patch_count++];
    }
    *slot = *patch;
    return MEL_OK;
}

int mel_runtime_register_sample(mel_runtime *runtime,
                                const mel_sample *sample) {
    if (!runtime || !sample || !sample->samples || sample->id == 0 ||
        sample->frames == 0 ||
        (sample->channels != 1 && sample->channels != 2) ||
        sample->sample_rate < MEL_SAMPLE_RATE_MIN ||
        sample->sample_rate > MEL_SAMPLE_RATE_MAX)
        return MEL_ERR_INVALID;
    mel_sample clean = *sample;
    if (clean.loop_end == 0 || clean.loop_end > clean.frames)
        clean.loop_end = clean.frames;
    if (clean.loop_start >= clean.loop_end) {
        clean.loop = 0;
        clean.loop_start = 0;
        clean.loop_end = clean.frames;
    }
    for (uint32_t i = 0; i < runtime->sample_count; ++i) {
        if (runtime->samples[i].id == clean.id) {
            runtime->samples[i] = clean;
            return MEL_OK;
        }
    }
    if (runtime->sample_count >= MEL_SAMPLE_SLOTS) return MEL_ERR_FULL;
    runtime->samples[runtime->sample_count++] = clean;
    return MEL_OK;
}

void mel_runtime_set_control(mel_runtime *runtime, uint32_t control,
                             float value) {
    if (!runtime || control >= MEL_CONTROL_COUNT) return;
    value = mel_sanitize_control_value(control, value);
    atomic_store_explicit(&runtime->control_bits[control],
                          mel_float_bits(value), memory_order_release);
}

float mel_runtime_get_control(const mel_runtime *runtime, uint32_t control) {
    if (!runtime || control >= MEL_CONTROL_COUNT) return 0.0f;
    return mel_bits_float(atomic_load_explicit(&runtime->control_bits[control],
                                               memory_order_acquire));
}

void mel_runtime_set_post_process(mel_runtime *runtime,
                                  mel_post_process_fn fn, void *user) {
    if (!runtime) return;
    runtime->post_fn = fn;
    runtime->post_user = fn ? user : NULL;
}

void mel_runtime_set_paused(mel_runtime *runtime, int paused) {
    if (!runtime) return;
    const uint32_t bit = paused ? 1u : 0u;
    uint32_t state = atomic_load_explicit(&runtime->pause_state,
                                          memory_order_acquire);
    for (;;) {
        if ((state & 1u) == bit) return;
        const uint32_t next = mel_pause_pack(mel_pause_epoch(state) + 1u,
                                             (int)bit);
        if (atomic_compare_exchange_weak_explicit(
                &runtime->pause_state, &state, next,
                memory_order_acq_rel, memory_order_acquire))
            return;
    }
}

int mel_runtime_is_paused(const mel_runtime *runtime) {
    if (!runtime) return 0;
    return mel_pause_is_paused(atomic_load_explicit(&runtime->pause_state,
                                                    memory_order_acquire));
}

void mel_runtime_reset(mel_runtime *runtime, uint32_t seed) {
    if (!runtime) return;
    atomic_store_explicit(&runtime->reset_seed, seed ? seed : 1u,
                          memory_order_release);
    atomic_fetch_add_explicit(&runtime->generation, 1u, memory_order_release);
}

MEL_INTERNAL_API void mel_internal_set_render_hook(
    mel_runtime *runtime, mel_frame_hook_fn frame, mel_reset_hook_fn reset,
    mel_free_hook_fn free_fn, void *user) {
    if (!runtime) return;
    free_hook_state(runtime);
    runtime->frame_hook = frame;
    runtime->reset_hook = reset;
    runtime->hook_free = free_fn;
    runtime->hook_user = user;
}

MEL_INTERNAL_API void mel_internal_note_score_step(mel_runtime *runtime) {
    if (!runtime) return;
    atomic_fetch_add_explicit(&runtime->score_steps, 1u, memory_order_relaxed);
}

void mel_runtime_get_stats(const mel_runtime *runtime,
                           mel_runtime_stats *stats) {
    if (!stats) return;
    memset(stats, 0, sizeof(*stats));
    if (!runtime) return;
    stats->dropped_events = atomic_load_explicit(&runtime->dropped_events,
                                                 memory_order_relaxed);
    stats->rendered_frames = atomic_load_explicit(&runtime->rendered_frames,
                                                  memory_order_relaxed);
    stats->score_steps = atomic_load_explicit(&runtime->score_steps,
                                              memory_order_relaxed);
    stats->dropped_voices = atomic_load_explicit(&runtime->dropped_voices,
                                                 memory_order_relaxed);
    stats->active_voices = atomic_load_explicit(&runtime->active_voice_count,
                                                memory_order_acquire);
    stats->pending_events = atomic_load_explicit(&runtime->pending_event_count,
                                                 memory_order_acquire);
    stats->dropped_future_events = atomic_load_explicit(
        &runtime->dropped_future_events, memory_order_relaxed);
}

int mel_runtime_get_voice_info(const mel_runtime *runtime,
                               uint32_t voice_index, mel_voice_info *info) {
    if (!runtime || !info || voice_index >= runtime->max_voices)
        return MEL_ERR_INVALID;
    const mel_voice_diag *diag = &runtime->diag[voice_index];
    memset(info, 0, sizeof(*info));
    for (;;) {
        const uint32_t sequence = atomic_load_explicit(&diag->sequence,
                                                       memory_order_acquire);
        if (sequence & 1u) continue;
        info->active = atomic_load_explicit(&diag->active,
                                            memory_order_relaxed);
        info->patch_id = atomic_load_explicit(&diag->patch_id,
                                              memory_order_relaxed);
        info->bus = atomic_load_explicit(&diag->bus, memory_order_relaxed);
        info->flags = atomic_load_explicit(&diag->flags, memory_order_relaxed);
        const uint32_t source = atomic_load_explicit(&diag->block_source,
                                                     memory_order_relaxed);
        info->block_source = source == UINT32_MAX ? UINT32_MAX : source;
        info->priority = atomic_load_explicit(&diag->priority,
                                              memory_order_relaxed);
        info->level = mel_bits_float(atomic_load_explicit(
            &diag->level_bits, memory_order_relaxed));
        for (uint32_t i = 0; i < 3; ++i)
            info->position[i] = mel_bits_float(atomic_load_explicit(
                &diag->position_bits[i], memory_order_relaxed));
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&diag->sequence, memory_order_relaxed) ==
            sequence)
            break;
    }
    return MEL_OK;
}

float mel_runtime_current_voice_level(const mel_runtime *runtime,
                                      uint32_t voice_index) {
    if (!runtime || voice_index >= runtime->max_voices) return 0.0f;
    const float level = mel_bits_float(atomic_load_explicit(
        &runtime->diag[voice_index].level_bits, memory_order_relaxed));
    return mel_clampf(level, 0.0f, 1.0e6f);
}
