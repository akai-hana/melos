/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Fixed-capacity Melos runtime: SPSC event intake, deterministic voice pool,
 * sample-clocked adaptive score, continuous control smoothing, non-spatial
 * effects, and final stereo mix.
 *
 * mel_runtime_render() and mel_runtime_render_buses() use only bounded
 * stack storage and preallocated runtime state. They do not allocate, lock,
 * log, or perform I/O.
 */
#include "mel_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct mel_split_ctx {
    int enabled;
    float *dry_mono;
    uint32_t max_sources;
    mel_source_block *info;
    uint32_t frames;
    uint32_t next_slot;
} mel_split_ctx;

static float sanitize_control(uint32_t control, float value) {
    if (!(value == value)) value = 0.0f;
    if (value > 3.402823466e+38f || value < -3.402823466e+38f) value = 0.0f;
    switch (control) {
        case MEL_CONTROL_MASTER_GAIN:
            return mel_clampf(value, 0.0f, 8.0f);
        case MEL_CONTROL_MUSIC_GAIN:
            return mel_clampf(value, 0.0f, 2.0f);
        default:
            return mel_clampf(value, 0.0f, 1.0f);
    }
}

void mel_get_limits(mel_limits *limits) {
    if (!limits) return;
    memset(limits, 0, sizeof(*limits));
    limits->abi_version = MEL_ABI_VERSION;
    limits->max_voices = MEL_MAX_VOICES;
    limits->max_patches = MEL_MAX_PATCHES;
    limits->max_samples = MEL_MAX_SAMPLES;
    limits->max_layers = MEL_MAX_LAYERS;
    limits->max_partials = MEL_MAX_PARTIALS;
    limits->max_event_params = MEL_MAX_EVENT_PARAMS;
    limits->max_steps = MEL_MAX_STEPS;
    limits->event_queue_capacity = MEL_EVENT_QUEUE_CAPACITY;
    limits->pending_events = MEL_PENDING_EVENTS;
    limits->drain_budget = MEL_DRAIN_BUDGET;
    limits->sample_rate_min = MEL_SAMPLE_RATE_MIN;
    limits->sample_rate_max = MEL_SAMPLE_RATE_MAX;
    limits->default_block_frames = MEL_DEFAULT_BLOCK_FRAMES;
}

void mel_runtime_config_default(mel_runtime_config *config) {
    if (!config) return;
    memset(config, 0, sizeof(*config));
    config->max_voices = 32;
    config->max_music_voices = 0;
    config->seed = 0x4d454c4fu;
    config->sample_rate = 48000;
    config->master_gain = 1.0f;
    config->control_smoothing_s = 0.03f;
    config->step_callback = NULL;
    config->step_user = NULL;
}

void mel_patch_default(mel_patch *patch) {
    if (!patch) return;
    memset(patch, 0, sizeof(*patch));
    patch->kind = MEL_PATCH_MODAL;
    patch->partial_count = 3;
    patch->base_freq = 440.0f;
    patch->duration_s = 0.5f;
    patch->gain = 0.5f;
    patch->brightness = 0.6f;
    patch->decay = 6.0f;
    patch->ratio = 0.5f;
    patch->index = 0.0f;
    patch->attack_s = 0.002f;
    patch->seed = 1;
}

void mel_effects_config_default(mel_effects_config *config) {
    if (!config) return;
    config->delay_time_s = 0.18f;
    config->delay_feedback = 0.25f;
    config->delay_mix = 0.0f;
    config->chorus_depth_s = 0.0f;
    config->chorus_mix = 0.0f;
    config->drive = 1.0f;
    config->duck_depth = 0.35f;
    config->duck_release_s = 0.16f;
    config->music_gain = 0.75f;
    config->sfx_gain = 0.85f;
    config->compressor_threshold = 0.6f;
    config->compressor_ratio = 4.0f;
}

static mel_patch *find_patch(mel_runtime *runtime, uint32_t id) {
    for (uint32_t i = 0; i < runtime->patch_count; ++i) {
        if (runtime->patches[i].id == id) return &runtime->patches[i];
    }
    return NULL;
}

static const mel_patch *find_patch_const(const mel_runtime *runtime,
                                           uint32_t id) {
    for (uint32_t i = 0; i < runtime->patch_count; ++i) {
        if (runtime->patches[i].id == id) return &runtime->patches[i];
    }
    return NULL;
}

static const mel_sample *find_sample(const mel_runtime *runtime,
                                       uint32_t id) {
    for (uint32_t i = 0; i < runtime->sample_count; ++i) {
        if (runtime->samples[i].id == id) return &runtime->samples[i];
    }
    return NULL;
}

static uint32_t count_active(const mel_runtime *runtime) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < runtime->max_voices; ++i) {
        if (runtime->voices[i].active) ++count;
    }
    return count;
}

static uint32_t count_active_music(const mel_runtime *runtime) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < runtime->max_voices; ++i) {
        if (runtime->voices[i].active && runtime->voices[i].music) ++count;
    }
    return count;
}

static void clear_all_voices(mel_runtime *runtime) {
    for (uint32_t i = 0; i < MEL_MAX_VOICES; ++i) {
        runtime->voices[i].active = 0;
        runtime->voices[i].block_source = -1;
    }
    atomic_store_explicit(&runtime->active_voice_count, 0,
                          memory_order_relaxed);
}

static void clear_fx_buffers(mel_runtime *runtime) {
    if (runtime->delay_l && runtime->delay_cap) {
        memset(runtime->delay_l, 0,
               (size_t)runtime->delay_cap * sizeof(float));
        memset(runtime->delay_r, 0,
               (size_t)runtime->delay_cap * sizeof(float));
    }
    if (runtime->chorus_l && runtime->chorus_cap) {
        memset(runtime->chorus_l, 0,
               (size_t)runtime->chorus_cap * sizeof(float));
        memset(runtime->chorus_r, 0,
               (size_t)runtime->chorus_cap * sizeof(float));
    }
    runtime->delay_pos = 0;
    runtime->chorus_pos = 0;
    runtime->chorus_phase = 0.0f;
    runtime->comp_env = 0.0f;
}

static void reset_state(mel_runtime *runtime, uint32_t seed) {
    clear_all_voices(runtime);
    runtime->pending_count = 0;
    atomic_store_explicit(&runtime->pending_event_count, 0,
                          memory_order_relaxed);
    runtime->seed = seed ? seed : 1u;
    runtime->score_frames = 0.0;
    runtime->next_step = 0;
    runtime->score_started = 0;
    runtime->duck_amount = 0.0f;
    runtime->duck_release_s = runtime->fx.duck_release_s;
    runtime->duck_seq_local = atomic_load_explicit(&runtime->duck_seq,
                                                   memory_order_acquire);
    clear_fx_buffers(runtime);
}

mel_runtime *mel_runtime_create(const mel_runtime_config *config,
                                    uint32_t sample_rate, char *err,
                                    size_t err_cap) {
    mel_runtime_config defaults;
    if (!config) {
        mel_runtime_config_default(&defaults);
        config = &defaults;
    }
    if (sample_rate == 0) sample_rate = config->sample_rate;
    if (sample_rate < MEL_SAMPLE_RATE_MIN ||
        sample_rate > MEL_SAMPLE_RATE_MAX) {
        if (err && err_cap) snprintf(err, err_cap, "mel: unsupported sample rate");
        return NULL;
    }
    mel_runtime *runtime = (mel_runtime *)calloc(1, sizeof(*runtime));
    if (!runtime) {
        if (err && err_cap) snprintf(err, err_cap, "mel: out of memory");
        return NULL;
    }
    runtime->max_voices = config->max_voices;
    if (runtime->max_voices == 0) runtime->max_voices = 32;
    if (runtime->max_voices > MEL_MAX_VOICES) runtime->max_voices = MEL_MAX_VOICES;
    runtime->max_music_voices = config->max_music_voices;
    if (runtime->max_music_voices == 0) {
        runtime->max_music_voices = runtime->max_voices / 2u;
        if (runtime->max_music_voices == 0) runtime->max_music_voices = 1u;
    }
    if (runtime->max_music_voices > runtime->max_voices)
        runtime->max_music_voices = runtime->max_voices;
    runtime->sample_rate = sample_rate;
    runtime->seed = config->seed ? config->seed : 1u;
    runtime->master_gain = isfinite(config->master_gain)
        ? mel_clampf(config->master_gain, 0.0f, 8.0f) : 1.0f;
    runtime->control_smoothing_s = isfinite(config->control_smoothing_s) &&
        config->control_smoothing_s > 0.0f ? config->control_smoothing_s : 0.03f;
    runtime->step_callback = config->step_callback;
    runtime->step_user = config->step_user;
    runtime->delay_cap = sample_rate;
    runtime->delay_l = (float *)calloc(runtime->delay_cap, sizeof(float));
    runtime->delay_r = (float *)calloc(runtime->delay_cap, sizeof(float));
    runtime->chorus_cap = MEL_CHORUS_MAX_SAMPLES;
    runtime->chorus_l = (float *)calloc(runtime->chorus_cap, sizeof(float));
    runtime->chorus_r = (float *)calloc(runtime->chorus_cap, sizeof(float));
    if (!runtime->delay_l || !runtime->delay_r ||
        !runtime->chorus_l || !runtime->chorus_r) {
        mel_runtime_destroy(runtime);
        if (err && err_cap) snprintf(err, err_cap, "mel: out of memory");
        return NULL;
    }
    mel_effects_config fx;
    mel_effects_config_default(&fx);
    runtime->fx = fx;
    runtime->fx_configured = 0;
    runtime->duck_release_s = fx.duck_release_s;
    for (uint32_t i = 0; i < MEL_MAX_VOICES; ++i) {
        runtime->voices[i].block_source = -1;
    }
    for (uint32_t i = 0; i < MEL_CONTROL_COUNT; ++i) {
        float initial = 0.0f;
        if (i == MEL_CONTROL_ENERGY) initial = 0.25f;
        if (i == MEL_CONTROL_MASTER_GAIN) initial = runtime->master_gain;
        if (i == MEL_CONTROL_MUSIC_GAIN) initial = 1.0f;
        runtime->controls[i] = initial;
        runtime->control_target[i] = initial;
        atomic_init(&runtime->control_bits[i], mel_float_bits(initial));
    }
    atomic_init(&runtime->event_head, 0);
    atomic_init(&runtime->event_tail, 0);
    atomic_init(&runtime->pending_event_count, 0);
    atomic_init(&runtime->active_voice_count, 0);
    atomic_init(&runtime->paused, 0);
    atomic_init(&runtime->generation, 1);
    atomic_init(&runtime->reset_seed, runtime->seed);
    atomic_init(&runtime->epoch, 1);
    atomic_init(&runtime->duck_request_depth, mel_float_bits(0.0f));
    atomic_init(&runtime->duck_request_release, mel_float_bits(0.16f));
    atomic_init(&runtime->duck_seq, 0);
    atomic_init(&runtime->dropped_events, 0);
    atomic_init(&runtime->rendered_frames, 0);
    atomic_init(&runtime->score_step, 0);
    atomic_init(&runtime->dropped_voices, 0);
    atomic_init(&runtime->dropped_future_events, 0);
    runtime->local_generation = atomic_load(&runtime->generation);
    runtime->local_epoch = atomic_load(&runtime->epoch);
    return runtime;
}

void mel_runtime_destroy(mel_runtime *runtime) {
    if (!runtime) return;
    free(runtime->delay_l);
    free(runtime->delay_r);
    free(runtime->chorus_l);
    free(runtime->chorus_r);
    free(runtime);
}

uint32_t mel_runtime_sample_rate(const mel_runtime *runtime) {
    return runtime ? runtime->sample_rate : 0;
}

uint32_t mel_runtime_max_voices(const mel_runtime *runtime) {
    return runtime ? runtime->max_voices : 0;
}

int mel_runtime_register_patch(mel_runtime *runtime,
                                 const mel_patch *patch) {
    if (!runtime || !patch) return MEL_ERR_INVALID;
    if (patch->id == 0) return MEL_ERR_INVALID;
    if (patch->kind < MEL_PATCH_MODAL || patch->kind > MEL_PATCH_CUSTOM)
        return MEL_ERR_INVALID;
    if (patch->kind == MEL_PATCH_CUSTOM && !patch->generator)
        return MEL_ERR_INVALID;
    mel_patch clean = *patch;
    if (!isfinite(clean.base_freq) || clean.base_freq <= 0.0f) clean.base_freq = 440.0f;
    if (!isfinite(clean.duration_s) || clean.duration_s <= 0.0f) clean.duration_s = 0.5f;
    if (clean.duration_s > 30.0f) clean.duration_s = 30.0f;
    if (!isfinite(clean.gain)) clean.gain = 0.5f;
    clean.gain = mel_clampf(clean.gain, 0.0f, 4.0f);
    clean.brightness = mel_clampf(isfinite(clean.brightness) ? clean.brightness : 0.5f, 0.0f, 1.0f);
    if (!isfinite(clean.decay) || clean.decay <= 0.0f) clean.decay = 1.0f;
    clean.decay = mel_clampf(clean.decay, 0.01f, 200.0f);
    if (!isfinite(clean.ratio)) clean.ratio = 0.5f;
    if (!isfinite(clean.index) || clean.index < 0.0f) clean.index = 0.0f;
    if (!isfinite(clean.attack_s) || clean.attack_s < 0.0f) clean.attack_s = 0.001f;
    if (clean.attack_s > 2.0f) clean.attack_s = 2.0f;
    if (clean.partial_count == 0) clean.partial_count = 3;
    if (clean.partial_count > MEL_MAX_PARTIALS) clean.partial_count = MEL_MAX_PARTIALS;
    if (clean.kind != MEL_PATCH_CUSTOM) {
        clean.generator = NULL;
        clean.generator_user = NULL;
    }
    for (uint32_t i = 0; i < MEL_GENERATOR_STATE_SIZE; ++i) {
        if (!isfinite(clean.generator_state[i])) clean.generator_state[i] = 0.0f;
    }
    mel_patch *slot = find_patch(runtime, clean.id);
    if (!slot) {
        if (runtime->patch_count >= MEL_PATCH_SLOTS) return MEL_ERR_FULL;
        slot = &runtime->patches[runtime->patch_count++];
    }
    *slot = clean;
    return MEL_OK;
}

int mel_runtime_register_sample(mel_runtime *runtime,
                                  const mel_sample *sample) {
    if (!runtime || !sample || !sample->samples || sample->id == 0 ||
        sample->frames == 0 || (sample->channels != 1 && sample->channels != 2) ||
        sample->sample_rate < MEL_SAMPLE_RATE_MIN ||
        sample->sample_rate > MEL_SAMPLE_RATE_MAX) {
        return MEL_ERR_INVALID;
    }
    mel_sample clean = *sample;
    if (clean.loop_end == 0 || clean.loop_end > clean.frames)
        clean.loop_end = clean.frames;
    if (clean.loop_start >= clean.loop_end) clean.loop_start = 0;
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

int mel_runtime_configure_score(mel_runtime *runtime, float bpm,
                                  uint32_t beats_per_bar,
                                  uint32_t steps_per_beat,
                                  const mel_layer_config *layers,
                                  uint32_t layer_count) {
    if (!runtime || (layer_count > 0 && !layers) ||
        layer_count > MEL_LAYER_SLOTS || !isfinite(bpm) ||
        bpm < 20.0f || bpm > 400.0f || beats_per_bar == 0 ||
        beats_per_bar > 16 || steps_per_beat == 0 || steps_per_beat > 16) {
        return MEL_ERR_INVALID;
    }
    for (uint32_t i = 0; i < layer_count; ++i) {
        if (!find_patch_const(runtime, layers[i].patch_id)) return MEL_ERR_INVALID;
        if (layers[i].role > MEL_LAYER_PERC) return MEL_ERR_INVALID;
        if (layers[i].steps > MEL_MAX_STEPS) return MEL_ERR_INVALID;
    }
    runtime->bpm = bpm;
    runtime->beats_per_bar = beats_per_bar;
    runtime->steps_per_beat = steps_per_beat;
    runtime->step_frames = ((double)runtime->sample_rate * 60.0) /
                           ((double)bpm * (double)steps_per_beat);
    if (runtime->step_frames < 16.0) runtime->step_frames = 16.0;
    runtime->layer_count = layer_count;
    for (uint32_t i = 0; i < layer_count; ++i) {
        const mel_layer_config *src = &layers[i];
        mel_layer_slot *dst = &runtime->layers[i];
        dst->patch_id = src->patch_id;
        dst->role = src->role;
        dst->step_mask = src->step_mask;
        dst->steps = src->steps ? src->steps : 16u;
        if (dst->steps > MEL_MAX_STEPS) dst->steps = MEL_MAX_STEPS;
        dst->gain = isfinite(src->gain) ? mel_clampf(src->gain, 0.0f, 4.0f) : 0.5f;
        dst->base_freq = isfinite(src->base_freq) && src->base_freq > 0.0f
            ? src->base_freq : 110.0f;
        dst->min_energy = mel_clampf(isfinite(src->min_energy)
            ? src->min_energy : 0.0f, 0.0f, 1.0f);
        dst->pattern_b_mask = src->pattern_b_mask;
        dst->pattern_b_every_bars = src->pattern_b_every_bars;
    }
    runtime->score_frames = 0.0;
    runtime->next_step = 0;
    runtime->score_started = 0;
    return MEL_OK;
}

int mel_runtime_configure_effects(mel_runtime *runtime,
                                    const mel_effects_config *effects) {
    if (!runtime || !effects) return MEL_ERR_INVALID;
    mel_effects_config clean = *effects;
    clean.delay_time_s = isfinite(clean.delay_time_s)
        ? mel_clampf(clean.delay_time_s, 0.0f, 1.0f) : 0.0f;
    clean.delay_feedback = isfinite(clean.delay_feedback)
        ? mel_clampf(clean.delay_feedback, 0.0f, 0.95f) : 0.0f;
    clean.delay_mix = isfinite(clean.delay_mix)
        ? mel_clampf(clean.delay_mix, 0.0f, 1.0f) : 0.0f;
    clean.chorus_depth_s = isfinite(clean.chorus_depth_s)
        ? mel_clampf(clean.chorus_depth_s, 0.0f, 0.02f) : 0.0f;
    clean.chorus_mix = isfinite(clean.chorus_mix)
        ? mel_clampf(clean.chorus_mix, 0.0f, 1.0f) : 0.0f;
    clean.drive = isfinite(clean.drive) ? mel_clampf(clean.drive, 1.0f, 8.0f) : 1.0f;
    clean.duck_depth = isfinite(clean.duck_depth)
        ? mel_clampf(clean.duck_depth, 0.0f, 1.0f) : 0.0f;
    clean.duck_release_s = isfinite(clean.duck_release_s)
        ? mel_clampf(clean.duck_release_s, 0.005f, 5.0f) : 0.16f;
    clean.music_gain = isfinite(clean.music_gain)
        ? mel_clampf(clean.music_gain, 0.0f, 2.0f) : 0.75f;
    clean.sfx_gain = isfinite(clean.sfx_gain)
        ? mel_clampf(clean.sfx_gain, 0.0f, 2.0f) : 0.85f;
    clean.compressor_threshold = isfinite(clean.compressor_threshold)
        ? mel_clampf(clean.compressor_threshold, 0.0f, 4.0f) : 0.6f;
    clean.compressor_ratio = isfinite(clean.compressor_ratio)
        ? mel_clampf(clean.compressor_ratio, 1.0f, 20.0f) : 4.0f;
    runtime->fx = clean;
    runtime->fx_configured = 1;
    runtime->duck_release_s = clean.duck_release_s;
    runtime->duck_amount = 0.0f;
    clear_fx_buffers(runtime);
    return MEL_OK;
}

int mel_runtime_post_event(mel_runtime *runtime,
                             const mel_event *event) {
    if (!runtime || !event) return MEL_ERR_INVALID;
    if (event->type != MEL_EVENT_PLAY && event->type != MEL_EVENT_DUCK)
        return MEL_ERR_INVALID;
    if (event->type == MEL_EVENT_PLAY &&
        !find_patch_const(runtime, event->patch_id)) {
        return MEL_ERR_INVALID;
    }
    mel_queued_event queued;
    memset(&queued, 0, sizeof(queued));
    queued.event = *event;
    if (!isfinite(queued.event.velocity) || queued.event.velocity <= 0.0f)
        queued.event.velocity = 1.0f;
    queued.event.velocity = mel_clampf(queued.event.velocity, 0.0f, 2.0f);
    if (!isfinite(queued.event.pitch) || queued.event.pitch <= 0.0f)
        queued.event.pitch = 1.0f;
    queued.event.pitch = mel_clampf(queued.event.pitch, 0.03125f, 32.0f);
    for (uint32_t i = 0; i < MEL_MAX_EVENT_PARAMS; ++i) {
        if (!isfinite(queued.event.params[i])) queued.event.params[i] = 0.0f;
    }
    for (uint32_t i = 0; i < 3; ++i) {
        if (!isfinite(queued.event.position[i])) queued.event.position[i] = 0.0f;
    }
    queued.generation = atomic_load_explicit(&runtime->generation,
                                             memory_order_acquire);
    queued.epoch = atomic_load_explicit(&runtime->epoch, memory_order_acquire);
    uint32_t tail = atomic_load_explicit(&runtime->event_tail,
                                         memory_order_relaxed);
    uint32_t head = atomic_load_explicit(&runtime->event_head,
                                         memory_order_acquire);
    if (tail - head >= MEL_EVENT_QUEUE_CAPACITY) {
        atomic_fetch_add_explicit(&runtime->dropped_events, 1,
                                  memory_order_relaxed);
        return MEL_ERR_FULL;
    }
    runtime->queue[tail & MEL_EVENT_MASK] = queued;
    atomic_store_explicit(&runtime->event_tail, tail + 1u, memory_order_release);
    return MEL_OK;
}

int mel_runtime_play(mel_runtime *runtime, uint32_t patch_id,
                       float velocity, float pitch, int32_t priority,
                       uint32_t flags, uint32_t seed, uint64_t timestamp_ns) {
    mel_event event;
    memset(&event, 0, sizeof(event));
    event.type = MEL_EVENT_PLAY;
    event.patch_id = patch_id;
    event.seed = seed;
    event.flags = flags;
    event.timestamp_ns = timestamp_ns;
    event.velocity = velocity;
    event.pitch = pitch;
    event.priority = priority;
    return mel_runtime_post_event(runtime, &event);
}

void mel_runtime_set_control(mel_runtime *runtime, uint32_t control,
                               float value) {
    if (!runtime || control >= MEL_CONTROL_COUNT) return;
    value = sanitize_control(control, value);
    atomic_store_explicit(&runtime->control_bits[control],
                          mel_float_bits(value), memory_order_release);
}

float mel_runtime_get_control(const mel_runtime *runtime,
                                uint32_t control) {
    if (!runtime || control >= MEL_CONTROL_COUNT) return 0.0f;
    return mel_bits_float(atomic_load_explicit(&runtime->control_bits[control],
                                                  memory_order_acquire));
}

void mel_runtime_set_paused(mel_runtime *runtime, int paused) {
    if (!runtime) return;
    const int next = paused ? 1 : 0;
    const int previous = atomic_exchange_explicit(&runtime->paused, next,
                                                   memory_order_acq_rel);
    if (previous != next) {
        atomic_fetch_add_explicit(&runtime->epoch, 1u, memory_order_release);
    }
}

int mel_runtime_is_paused(const mel_runtime *runtime) {
    return runtime ? atomic_load_explicit(&runtime->paused,
                                          memory_order_acquire) : 0;
}

void mel_runtime_reset(mel_runtime *runtime, uint32_t seed) {
    if (!runtime) return;
    atomic_store_explicit(&runtime->reset_seed, seed ? seed : 1u,
                          memory_order_release);
    atomic_fetch_add_explicit(&runtime->generation, 1u, memory_order_release);
}

void mel_runtime_duck(mel_runtime *runtime, float depth, float seconds) {
    if (!runtime) return;
    if (!isfinite(depth)) depth = 0.0f;
    if (!isfinite(seconds)) seconds = 0.0f;
    depth = mel_clampf(depth, 0.0f, 1.0f);
    seconds = mel_clampf(seconds, 0.0f, 5.0f);
    atomic_store_explicit(&runtime->duck_request_depth, mel_float_bits(depth),
                          memory_order_relaxed);
    atomic_store_explicit(&runtime->duck_request_release, mel_float_bits(seconds),
                          memory_order_relaxed);
    atomic_fetch_add_explicit(&runtime->duck_seq, 1u, memory_order_release);
}

/* ---- render-thread helpers ------------------------------------------------- */

static void adjust_pending_count(mel_runtime *runtime) {
    atomic_store_explicit(&runtime->pending_event_count, runtime->pending_count,
                          memory_order_relaxed);
}

static void pending_insert(mel_runtime *runtime, const mel_event *event,
                           uint64_t target_frame) {
    if (runtime->pending_count >= MEL_PENDING_EVENTS) {
        atomic_fetch_add_explicit(&runtime->dropped_future_events, 1,
                                  memory_order_relaxed);
        return;
    }
    uint32_t pos = runtime->pending_count;
    while (pos > 0 && runtime->pending[pos - 1].target_frame > target_frame) {
        runtime->pending[pos] = runtime->pending[pos - 1];
        --pos;
    }
    runtime->pending[pos].event = *event;
    runtime->pending[pos].target_frame = target_frame;
    runtime->pending_count++;
    adjust_pending_count(runtime);
}

static void pending_pop(mel_runtime *runtime) {
    if (runtime->pending_count == 0) return;
    for (uint32_t i = 1; i < runtime->pending_count; ++i) {
        runtime->pending[i - 1] = runtime->pending[i];
    }
    runtime->pending_count--;
    adjust_pending_count(runtime);
}

static int assign_spatial_slot(mel_split_ctx *ctx, mel_voice *voice,
                               uint32_t voice_index) {
    if (!ctx || !ctx->enabled || !ctx->dry_mono || !ctx->info ||
        ctx->next_slot >= ctx->max_sources || ctx->frames == 0) {
        voice->block_source = -1;
        return 0;
    }
    const uint32_t slot = ctx->next_slot++;
    float *dst = ctx->dry_mono + (size_t)slot * (size_t)ctx->frames;
    memset(dst, 0, (size_t)ctx->frames * sizeof(float));
    mel_source_block *info = &ctx->info[slot];
    memset(info, 0, sizeof(*info));
    info->voice_index = voice_index;
    info->patch_id = voice->patch_id;
    info->flags = voice->flags;
    info->position[0] = voice->position[0];
    info->position[1] = voice->position[1];
    info->position[2] = voice->position[2];
    info->gain = 1.0f;
    voice->block_source = (int32_t)slot;
    return 1;
}

static int start_voice(mel_runtime *runtime, const mel_patch *patch,
                       const mel_event *event, int force_music,
                       mel_split_ctx *ctx) {
    const mel_sample *sample = NULL;
    if (patch->kind == MEL_PATCH_SAMPLE) {
        sample = find_sample(runtime, patch->sample_id);
        if (!sample) {
            atomic_fetch_add_explicit(&runtime->dropped_voices, 1,
                                      memory_order_relaxed);
            return 0;
        }
    }
    const int music = force_music || (event->flags & MEL_EVENT_FLAG_MUSIC) ||
                      (patch->flags & MEL_PATCH_FLAG_MUSIC);
    if (music && count_active_music(runtime) >= runtime->max_music_voices) {
        atomic_fetch_add_explicit(&runtime->dropped_voices, 1,
                                  memory_order_relaxed);
        return 0;
    }
    int32_t priority = event->priority;
    if (event->flags & MEL_EVENT_FLAG_HIGH_PRIORITY) {
        if (priority <= 0x7fffffff - 10000) priority += 10000;
    }

    int slot = -1;
    for (uint32_t i = 0; i < runtime->max_voices; ++i) {
        if (!runtime->voices[i].active) {
            slot = (int)i;
            break;
        }
    }
    if (slot < 0) {
        int victim = -1;
        for (uint32_t i = 0; i < runtime->max_voices; ++i) {
            if (!runtime->voices[i].active) continue;
            if (victim < 0 || runtime->voices[i].priority < runtime->voices[victim].priority ||
                (runtime->voices[i].priority == runtime->voices[victim].priority &&
                 runtime->voices[i].serial < runtime->voices[victim].serial)) {
                victim = (int)i;
            }
        }
        if (victim < 0 || priority <= runtime->voices[victim].priority) {
            atomic_fetch_add_explicit(&runtime->dropped_voices, 1,
                                      memory_order_relaxed);
            return 0;
        }
        slot = victim;
    }

    mel_voice *voice = &runtime->voices[slot];
    memset(voice, 0, sizeof(*voice));
    voice->active = 1;
    voice->music = music;
    voice->spatial = (event->flags & MEL_EVENT_FLAG_SPATIAL) != 0;
    voice->patch_id = patch->id;
    voice->kind = patch->kind;
    voice->flags = event->flags;
    voice->sample_id = patch->sample_id;
    voice->sample = sample;
    voice->serial = ++runtime->next_serial;
    voice->priority = priority;
    voice->seed = event->seed ? event->seed
        : mel_hash_u32(runtime->seed ^ (voice->serial * 2654435761u));
    voice->rng = voice->seed ? voice->seed : 1u;
    voice->duration_s = patch->duration_s;
    voice->attack_s = patch->attack_s;
    voice->gain = patch->gain;
    voice->velocity = event->velocity;
    voice->brightness = patch->brightness;
    voice->decay = patch->decay;
    voice->ratio = patch->ratio;
    voice->index = patch->kind == MEL_PATCH_MODAL
        ? (float)patch->partial_count : patch->index;
    voice->base_freq = patch->base_freq;
    voice->pitch = event->pitch;
    voice->block_source = -1;
    voice->generator = patch->generator;
    voice->generator_user = patch->generator_user;
    for (uint32_t i = 0; i < MEL_GENERATOR_STATE_SIZE; ++i) {
        voice->generator_state[i] = patch->generator_state[i];
    }
    for (uint32_t i = 0; i < 3; ++i) voice->position[i] = event->position[i];
    const float brightness_delta = mel_clampf(event->params[0], -1.0f, 1.0f);
    voice->brightness = mel_clampf(voice->brightness + brightness_delta * 0.5f,
                                     0.0f, 1.0f);
    if (event->params[1] > 0.0f) {
        voice->decay *= mel_clampf(event->params[1], 0.05f, 8.0f);
    }
    if (event->params[2] > 0.0f) {
        voice->gain *= mel_clampf(event->params[2], 0.0f, 8.0f);
    }
    if (voice->spatial && ctx && ctx->enabled) {
        if (!assign_spatial_slot(ctx, voice, (uint32_t)slot)) {
            voice->active = 0;
            atomic_fetch_add_explicit(&runtime->dropped_voices, 1,
                                      memory_order_relaxed);
            return 0;
        }
    }
    return 1;
}

static void apply_duck(mel_runtime *runtime, float depth, float release) {
    if (!isfinite(depth)) depth = 0.0f;
    depth = mel_clampf(depth, 0.0f, 1.0f);
    if (release <= 0.0f || !isfinite(release)) release = runtime->fx.duck_release_s;
    release = mel_clampf(release, 0.005f, 5.0f);
    if (depth > runtime->duck_amount) runtime->duck_amount = depth;
    runtime->duck_release_s = release;
}

static void apply_event(mel_runtime *runtime, const mel_event *event,
                        mel_split_ctx *ctx) {
    if (event->type == MEL_EVENT_DUCK) {
        const float depth = event->params[0] > 0.0f
            ? event->params[0] : runtime->fx.duck_depth;
        const float release = event->params[1] > 0.0f
            ? event->params[1] : runtime->fx.duck_release_s;
        apply_duck(runtime, depth, release);
        return;
    }
    if (event->type != MEL_EVENT_PLAY) return;
    mel_patch *patch = find_patch(runtime, event->patch_id);
    if (!patch) return;
    if (event->flags & MEL_EVENT_FLAG_DUCK_MUSIC) {
        apply_duck(runtime, runtime->fx.duck_depth, runtime->fx.duck_release_s);
    }
    start_voice(runtime, patch, event, 0, ctx);
}

static void score_trigger_step(mel_runtime *runtime, mel_split_ctx *ctx) {
    static const int arp_notes[16] = {
        0, 7, 12, 7, 3, 10, 15, 10, 0, 12, 7, 15, 5, 12, 19, 7
    };
    const uint32_t step = runtime->next_step;
    const float energy = mel_clampf(runtime->controls[MEL_CONTROL_ENERGY], 0.0f, 1.0f);
    const float mod_1 = mel_clampf(runtime->controls[MEL_CONTROL_MOD_1], 0.0f, 1.0f);
    const float mod_2 = mel_clampf(runtime->controls[MEL_CONTROL_MOD_2], 0.0f, 1.0f);
    const float mod_3 = mel_clampf(runtime->controls[MEL_CONTROL_MOD_3], 0.0f, 1.0f);
    const uint64_t steps_per_bar = (uint64_t)runtime->beats_per_bar *
                                   (uint64_t)runtime->steps_per_beat;
    const uint64_t bar = steps_per_bar ? (uint64_t)step / steps_per_bar : 0u;
    const uint32_t step_in_bar = steps_per_bar
        ? (uint32_t)((uint64_t)step % steps_per_bar) : 0u;
    for (uint32_t li = 0; li < runtime->layer_count; ++li) {
        const mel_layer_slot *layer = &runtime->layers[li];
        if (energy + 0.0001f < layer->min_energy) continue;
        const uint32_t steps = layer->steps ? layer->steps : 16u;
        const uint32_t pattern_index = step % steps;
        uint32_t mask = layer->step_mask;
        if (layer->pattern_b_mask != 0u && layer->pattern_b_every_bars != 0u) {
            if (((bar / (uint64_t)layer->pattern_b_every_bars) & 1u) != 0u) {
                mask = layer->pattern_b_mask;
            }
        }
        if (pattern_index >= 32u ||
            ((mask >> pattern_index) & 1u) == 0u) continue;
        mel_patch *patch = find_patch(runtime, layer->patch_id);
        if (!patch) continue;
        float freq_ratio = layer->base_freq / (patch->base_freq > 1.0f ? patch->base_freq : 1.0f);
        if (!isfinite(freq_ratio) || freq_ratio <= 0.0f) freq_ratio = 1.0f;
        float pitch = freq_ratio;
        float velocity = layer->gain;
        switch (layer->role) {
            case MEL_LAYER_BASS:
                velocity *= 0.55f + 0.35f * energy;
                pitch *= 1.0f;
                break;
            case MEL_LAYER_ARP: {
                const int semitone = arp_notes[(step + li) & 15u];
                const int octave_shift = (mod_3 > 0.65f && (step & 2u)) ? 12 : 0;
                pitch *= powf(2.0f, (float)(semitone + octave_shift) / 12.0f);
                velocity *= (0.35f + 0.55f * energy) * (0.75f + 0.25f * mod_3);
                break;
            }
            case MEL_LAYER_PAD:
                velocity *= (0.35f + 0.40f * energy) * (0.80f + 0.20f * mod_2);
                pitch *= 1.0f;
                break;
            case MEL_LAYER_PERC:
            default:
                velocity *= (0.50f + 0.50f * energy) * (0.60f + 0.40f * mod_2);
                pitch *= 1.0f;
                break;
        }
        mel_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = MEL_EVENT_PLAY;
        ev.patch_id = layer->patch_id;
        ev.seed = mel_hash_u32(runtime->seed ^ (step * 2246822519u) ^
                               (li * 3266489917u) ^ layer->patch_id);
        ev.flags = MEL_EVENT_FLAG_MUSIC;
        ev.velocity = mel_clampf(velocity, 0.05f, 2.0f);
        ev.pitch = mel_clampf(pitch, 0.25f, 8.0f);
        ev.params[0] = (energy - 0.55f) * 0.6f + mod_2 * 0.10f + mod_1 * 0.10f;
        ev.params[1] = 1.0f;
        ev.params[2] = 1.0f;
        ev.priority = MEL_PRIORITY_MUSIC;
        start_voice(runtime, patch, &ev, 1, ctx);
    }
    if (runtime->step_callback) {
        runtime->step_callback(runtime->step_user, (uint64_t)step, (uint32_t)bar,
                               step_in_bar);
    }
    runtime->next_step++;
    atomic_fetch_add_explicit(&runtime->score_step, 1, memory_order_relaxed);
}

static void drain_queue(mel_runtime *runtime, uint64_t frame_index,
                        uint64_t anchor_ns, uint32_t frames, int paused) {
    uint32_t drained = 0;
    while (drained < MEL_DRAIN_BUDGET) {
        const uint32_t tail = atomic_load_explicit(&runtime->event_tail,
                                                   memory_order_acquire);
        const uint32_t head = atomic_load_explicit(&runtime->event_head,
                                                   memory_order_relaxed);
        if (head == tail) break;
        const mel_queued_event queued = runtime->queue[head & MEL_EVENT_MASK];
        atomic_store_explicit(&runtime->event_head, head + 1u,
                              memory_order_release);
        drained++;
        if (paused) continue;
        if (queued.generation != runtime->local_generation ||
            queued.epoch != runtime->local_epoch) {
            continue;
        }
        uint64_t target = frame_index;
        if (queued.event.timestamp_ns != 0 && anchor_ns != 0 &&
            queued.event.timestamp_ns > anchor_ns) {
            const uint64_t delta = queued.event.timestamp_ns - anchor_ns;
            const double offset_d = ((double)delta * (double)runtime->sample_rate) / 1.0e9;
            uint64_t offset = offset_d > 1.0e12 ? (uint64_t)1.0e12
                : (uint64_t)(offset_d + 0.5);
            target = frame_index + offset;
        }
        pending_insert(runtime, &queued.event, target);
    }
    if (frames == 0) adjust_pending_count(runtime);
}

static float chorus_read(const float *buffer, uint32_t cap, float pos,
                         float delay) {
    float read = pos - delay;
    if (read < 0.0f) read += (float)cap;
    if (read >= (float)cap) read -= (float)cap;
    uint32_t i0 = (uint32_t)read;
    if (i0 >= cap) i0 = 0;
    const uint32_t i1 = i0 + 1u < cap ? i0 + 1u : 0u;
    const float frac = read - (float)i0;
    return buffer[i0] + (buffer[i1] - buffer[i0]) * frac;
}

static void process_music_fx(mel_runtime *runtime, float in_l, float in_r,
                             float *out_l, float *out_r, float dt) {
    float l = mel_sanitize(in_l);
    float r = mel_sanitize(in_r);

    if (runtime->fx.chorus_depth_s > 0.0f && runtime->fx.chorus_mix > 0.0f) {
        const uint32_t cap = runtime->chorus_cap;
        float depth_samples = runtime->fx.chorus_depth_s * (float)runtime->sample_rate;
        if (depth_samples > (float)(cap / 2u - 2u)) depth_samples = (float)(cap / 2u - 2u);
        if (depth_samples < 1.0f) depth_samples = 1.0f;
        runtime->chorus_phase += 0.25f * dt;
        if (runtime->chorus_phase >= 1.0f) runtime->chorus_phase -= 1.0f;
        const float lfo_l = 0.5f + 0.5f * sinf((float)(2.0 * M_PI) * runtime->chorus_phase);
        const float lfo_r = 0.5f + 0.5f * sinf((float)(2.0 * M_PI) * (runtime->chorus_phase + 0.25f));
        const float dl = 1.0f + lfo_l * depth_samples;
        const float dr = 1.0f + lfo_r * depth_samples;
        const float wet_l = chorus_read(runtime->chorus_l, cap,
                                        (float)runtime->chorus_pos, dl);
        const float wet_r = chorus_read(runtime->chorus_r, cap,
                                        (float)runtime->chorus_pos, dr);
        runtime->chorus_l[runtime->chorus_pos] = l;
        runtime->chorus_r[runtime->chorus_pos] = r;
        runtime->chorus_pos = (runtime->chorus_pos + 1u) % cap;
        const float mix = runtime->fx.chorus_mix;
        l = l * (1.0f - mix) + wet_l * mix;
        r = r * (1.0f - mix) + wet_r * mix;
    }

    if (runtime->fx.delay_time_s > 0.0f &&
        (runtime->fx.delay_mix > 0.0f || runtime->fx.delay_feedback > 0.0f)) {
        const uint32_t cap = runtime->delay_cap;
        if (cap > 1u) {
            uint32_t delay_samples = (uint32_t)(runtime->fx.delay_time_s *
                                                (float)runtime->sample_rate + 0.5f);
            if (delay_samples < 1u) delay_samples = 1u;
            if (delay_samples >= cap) delay_samples = cap - 1u;
            const uint32_t read_pos = (runtime->delay_pos + cap - delay_samples) % cap;
            const float dl = runtime->delay_l[read_pos];
            const float dr = runtime->delay_r[read_pos];
            runtime->delay_l[runtime->delay_pos] =
                mel_sanitize(l + dl * runtime->fx.delay_feedback);
            runtime->delay_r[runtime->delay_pos] =
                mel_sanitize(r + dr * runtime->fx.delay_feedback);
            runtime->delay_pos = (runtime->delay_pos + 1u) % cap;
            l += dl * runtime->fx.delay_mix;
            r += dr * runtime->fx.delay_mix;
        }
    }
    *out_l = l;
    *out_r = r;
}

static int render_impl(mel_runtime *runtime, float *stereo_out,
                       float *dry_mono, uint32_t max_sources,
                       mel_source_block *source_info, uint32_t frames,
                       uint64_t frame_index, uint64_t anchor_ns,
                       float master_gain, int split) {
    if (!runtime) return MEL_ERR_INVALID;
    if (frames > 0 && !stereo_out) return MEL_ERR_INVALID;
    if (split && frames > 0 && max_sources > 0 &&
        (!dry_mono || !source_info)) {
        return MEL_ERR_INVALID;
    }
    if (max_sources > MEL_MAX_VOICES) max_sources = MEL_MAX_VOICES;
    float master_arg = isfinite(master_gain) ? master_gain : 1.0f;
    master_arg = mel_clampf(master_arg, 0.0f, 8.0f);

    /* Lifecycle transitions from producer-side control functions. */
    const uint32_t gen = atomic_load_explicit(&runtime->generation,
                                               memory_order_acquire);
    if (gen != runtime->local_generation) {
        runtime->local_generation = gen;
        runtime->local_epoch = atomic_load_explicit(&runtime->epoch,
                                                    memory_order_acquire);
        const uint32_t reset_seed = atomic_load_explicit(&runtime->reset_seed,
                                                         memory_order_acquire);
        reset_state(runtime, reset_seed);
    }
    const uint32_t epoch = atomic_load_explicit(&runtime->epoch,
                                                 memory_order_acquire);
    if (epoch != runtime->local_epoch) {
        runtime->local_epoch = epoch;
        runtime->pending_count = 0;
        adjust_pending_count(runtime);
    }

    for (uint32_t c = 0; c < MEL_CONTROL_COUNT; ++c) {
        runtime->control_target[c] = mel_bits_float(
            atomic_load_explicit(&runtime->control_bits[c],
                                 memory_order_acquire));
    }
    const uint32_t duck_seq = atomic_load_explicit(&runtime->duck_seq,
                                                    memory_order_acquire);
    if (duck_seq != runtime->duck_seq_local) {
        runtime->duck_seq_local = duck_seq;
        const float depth = mel_bits_float(atomic_load_explicit(
            &runtime->duck_request_depth, memory_order_relaxed));
        const float release = mel_bits_float(atomic_load_explicit(
            &runtime->duck_request_release, memory_order_relaxed));
        apply_duck(runtime, depth, release);
    }
    const int paused = atomic_load_explicit(&runtime->paused,
                                            memory_order_acquire);

    mel_split_ctx ctx;
    ctx.enabled = split ? 1 : 0;
    ctx.dry_mono = dry_mono;
    ctx.max_sources = max_sources;
    ctx.info = source_info;
    ctx.frames = frames;
    ctx.next_slot = 0;

    if (ctx.enabled) {
        if (source_info && max_sources > 0 && frames > 0) {
            memset(source_info, 0, (size_t)max_sources * sizeof(*source_info));
        }
        for (uint32_t i = 0; i < runtime->max_voices; ++i) {
            mel_voice *voice = &runtime->voices[i];
            voice->block_source = -1;
            if (voice->active && voice->spatial) {
                if (!assign_spatial_slot(&ctx, voice, i)) {
                    voice->active = 0;
                    atomic_fetch_add_explicit(&runtime->dropped_voices, 1,
                                              memory_order_relaxed);
                }
            }
        }
    } else {
        for (uint32_t i = 0; i < runtime->max_voices; ++i) {
            runtime->voices[i].block_source = -1;
        }
    }

    drain_queue(runtime, frame_index, anchor_ns, frames, paused);
    if (frames == 0) {
        atomic_store_explicit(&runtime->active_voice_count,
                              count_active(runtime), memory_order_relaxed);
        return MEL_OK;
    }

    const float dt = 1.0f / (float)runtime->sample_rate;
    const float control_coeff = runtime->control_smoothing_s > 0.0f
        ? 1.0f - expf(-dt / runtime->control_smoothing_s) : 1.0f;

    for (uint32_t i = 0; i < frames; ++i) {
        const uint64_t abs_frame = frame_index + (uint64_t)i;

        while (runtime->pending_count > 0 &&
               runtime->pending[0].target_frame <= abs_frame) {
            const mel_event ev = runtime->pending[0].event;
            pending_pop(runtime);
            apply_event(runtime, &ev, &ctx);
        }

        for (uint32_t c = 0; c < MEL_CONTROL_COUNT; ++c) {
            runtime->controls[c] +=
                (runtime->control_target[c] - runtime->controls[c]) * control_coeff;
        }

        if (!paused && (runtime->layer_count > 0 || runtime->step_callback)) {
            if (!runtime->score_started) {
                score_trigger_step(runtime, &ctx);
                runtime->score_started = 1;
                runtime->score_frames = 0.0;
            } else if (runtime->score_frames >= runtime->step_frames) {
                runtime->score_frames -= runtime->step_frames;
                score_trigger_step(runtime, &ctx);
            }
            runtime->score_frames += 1.0;
        }

        if (runtime->duck_amount > 0.0f) {
            const float release = runtime->duck_release_s > 0.001f
                ? runtime->duck_release_s : 0.001f;
            runtime->duck_amount *= expf(-dt / release);
            if (runtime->duck_amount < 0.00001f) runtime->duck_amount = 0.0f;
        }

        float music_l = 0.0f;
        float music_r = 0.0f;
        float sfx_l = 0.0f;
        float sfx_r = 0.0f;

        for (uint32_t vi = 0; vi < runtime->max_voices; ++vi) {
            mel_voice *voice = &runtime->voices[vi];
            if (!voice->active) continue;
            float vl = 0.0f;
            float vr = 0.0f;
            mel_voice_sample(voice, voice->sample, runtime->sample_rate,
                               dt, &vl, &vr);
            if (voice->spatial && ctx.enabled) {
                if (voice->block_source >= 0) {
                    float *dst = ctx.dry_mono +
                        (size_t)voice->block_source * (size_t)frames;
                    dst[i] = mel_sanitize((vl + vr) * 0.5f);
                }
            } else if (voice->music) {
                music_l += vl;
                music_r += vr;
            } else {
                sfx_l += vl;
                sfx_r += vr;
            }
            voice->age_s += dt;
            if (voice->age_s >= voice->duration_s) {
                voice->active = 0;
            }
        }

        float wet_music_l = 0.0f;
        float wet_music_r = 0.0f;
        process_music_fx(runtime, music_l, music_r,
                         &wet_music_l, &wet_music_r, dt);
        const float music_gain =
            runtime->fx.music_gain * runtime->controls[MEL_CONTROL_MUSIC_GAIN] *
            (1.0f - runtime->duck_amount * runtime->fx.duck_depth);
        wet_music_l *= music_gain;
        wet_music_r *= music_gain;
        sfx_l *= runtime->fx.sfx_gain;
        sfx_r *= runtime->fx.sfx_gain;

        float out_l = wet_music_l + sfx_l;
        float out_r = wet_music_r + sfx_r;

        if (runtime->fx.drive > 1.0001f) {
            const float d = runtime->fx.drive;
            const float norm = tanhf(d);
            out_l = tanhf(out_l * d) / norm;
            out_r = tanhf(out_r * d) / norm;
        }
        const float env = fmaxf(fabsf(out_l), fabsf(out_r));
        const float env_coeff = 1.0f - expf(-dt / 0.01f);
        runtime->comp_env += (env - runtime->comp_env) * env_coeff;
        if (runtime->fx.compressor_ratio > 1.0001f &&
            runtime->fx.compressor_threshold > 0.0f &&
            runtime->comp_env > runtime->fx.compressor_threshold) {
            const float compressed = runtime->fx.compressor_threshold +
                (runtime->comp_env - runtime->fx.compressor_threshold) /
                runtime->fx.compressor_ratio;
            const float gain_red = compressed / runtime->comp_env;
            out_l *= gain_red;
            out_r *= gain_red;
        }
        const float master = master_arg * runtime->controls[MEL_CONTROL_MASTER_GAIN];
        out_l = mel_clampf(mel_sanitize(out_l * master), -1.0f, 1.0f);
        out_r = mel_clampf(mel_sanitize(out_r * master), -1.0f, 1.0f);
        stereo_out[(size_t)i * 2u] = out_l;
        stereo_out[(size_t)i * 2u + 1u] = out_r;
    }

    atomic_store_explicit(&runtime->active_voice_count, count_active(runtime),
                          memory_order_relaxed);
    atomic_fetch_add_explicit(&runtime->rendered_frames, frames,
                              memory_order_relaxed);
    return ctx.enabled ? (int)ctx.next_slot : MEL_OK;
}

int mel_runtime_render(mel_runtime *runtime, float *out, uint32_t frames,
                         uint64_t frame_index, uint64_t anchor_ns,
                         float master_gain) {
    if (frames == 0 && out != NULL) out = NULL;
    return render_impl(runtime, out, NULL, 0, NULL, frames, frame_index,
                       anchor_ns, master_gain, 0) < 0 ? MEL_ERR_INVALID : MEL_OK;
}

int mel_runtime_render_buses(mel_runtime *runtime, float *stereo_2d,
                               float *dry_mono, uint32_t max_sources,
                               mel_source_block *source_info,
                               uint32_t frames, uint64_t frame_index,
                               uint64_t anchor_ns, float master_gain) {
    return render_impl(runtime, stereo_2d, dry_mono, max_sources, source_info,
                       frames, frame_index, anchor_ns, master_gain, 1);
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
    stats->score_step = atomic_load_explicit(&runtime->score_step,
                                              memory_order_relaxed);
    stats->dropped_voices = atomic_load_explicit(&runtime->dropped_voices,
                                                  memory_order_relaxed);
    stats->active_voices = atomic_load_explicit(&runtime->active_voice_count,
                                                 memory_order_relaxed);
    stats->pending_events = atomic_load_explicit(&runtime->pending_event_count,
                                                  memory_order_relaxed);
    stats->dropped_future_events = atomic_load_explicit(
        &runtime->dropped_future_events, memory_order_relaxed);
}

float mel_runtime_current_voice_level(const mel_runtime *runtime,
                                        uint32_t voice_index) {
    if (!runtime || voice_index >= MEL_MAX_VOICES) return 0.0f;
    if (!runtime->voices[voice_index].active) return 0.0f;
    return mel_clampf(fabsf(mel_sanitize(runtime->voices[voice_index].last_l)),
                        0.0f, 1.0e6f);
}
