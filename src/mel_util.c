/* SPDX-License-Identifier: MPL-2.0 */
#include "mel_internal.h"

#include <string.h>

const char *mel_result_message(int result) {
    switch (result) {
        case MEL_OK: return "ok";
        case MEL_ERR_INVALID: return "invalid argument";
        case MEL_ERR_FULL: return "capacity exhausted";
        case MEL_ERR_UNSUPPORTED: return "unsupported";
        default: return "unknown error";
    }
}

void mel_get_limits(mel_limits *limits) {
    if (!limits) return;
    memset(limits, 0, sizeof(*limits));
    limits->abi_version = MEL_ABI_VERSION;
    limits->max_voices = MEL_MAX_VOICES;
    limits->max_patches = MEL_MAX_PATCHES;
    limits->max_samples = MEL_MAX_SAMPLES;
    limits->max_partials = MEL_MAX_PARTIALS;
    limits->max_steps = MEL_MAX_STEPS;
    limits->max_tracks = MEL_MAX_TRACKS;
    limits->generator_state_size = MEL_GENERATOR_STATE_SIZE;
    limits->event_queue_capacity = MEL_EVENT_QUEUE_CAPACITY;
    limits->pending_events = MEL_PENDING_EVENTS;
    limits->drain_budget = MEL_DRAIN_BUDGET;
    limits->sample_rate_min = MEL_SAMPLE_RATE_MIN;
    limits->sample_rate_max = MEL_SAMPLE_RATE_MAX;
    limits->default_block_frames = MEL_DEFAULT_BLOCK_FRAMES;
    limits->bus_count = MEL_BUS_COUNT;
    limits->control_count = MEL_CONTROL_COUNT;
}

void mel_runtime_config_default(mel_runtime_config *config) {
    if (!config) return;
    memset(config, 0, sizeof(*config));
    config->max_voices = MEL_MAX_VOICES < MEL_DEFAULT_MAX_VOICES
        ? MEL_MAX_VOICES : MEL_DEFAULT_MAX_VOICES;
    config->seed = 0x4d454c4fu;
    config->sample_rate = MEL_DEFAULT_SAMPLE_RATE;
    config->master_gain = 1.0f;
    config->control_smoothing_s = MEL_DEFAULT_CONTROL_SMOOTHING_S;
}

void mel_patch_init(mel_patch *patch, uint32_t id, uint32_t kind) {
    if (!patch) return;
    memset(patch, 0, sizeof(*patch));
    patch->id = id;
    patch->kind = kind;
    patch->base_freq = 440.0f;
    patch->duration_s = 0.5f;
    patch->gain = 0.5f;
    patch->brightness = 0.6f;
    patch->decay = 6.0f;
    patch->attack_s = 0.002f;
    patch->seed = 1;
    switch (kind) {
        case MEL_PATCH_MODAL:
            patch->params.modal.partial_count = 3;
            patch->params.modal.stretch = 0.5f;
            break;
        case MEL_PATCH_TRANSIENT:
            patch->params.transient.sweep = 0.25f;
            patch->params.transient.shimmer = 1.0f;
            break;
        case MEL_PATCH_FM:
            patch->params.fm.ratio = 0.5f;
            patch->params.fm.index = 0.0f;
            break;
        case MEL_PATCH_SAMPLE:
            patch->params.sample.sample_id = 0;
            break;
        case MEL_PATCH_CUSTOM:
            patch->params.custom.generator = NULL;
            patch->params.custom.user = NULL;
            break;
        case MEL_PATCH_TONE:
        case MEL_PATCH_NOISE:
        default:
            break;
    }
}

int mel_patch_validate(const mel_patch *patch) {
    if (!patch || patch->id == 0) return MEL_ERR_INVALID;
    if (patch->kind < MEL_PATCH_MODAL || patch->kind > MEL_PATCH_CUSTOM)
        return MEL_ERR_INVALID;
    if ((patch->flags & ~MEL_PATCH_FLAG_SPATIAL) != 0) return MEL_ERR_INVALID;
    if (!mel_isfinite(patch->base_freq) || patch->base_freq <= 0.0f ||
        patch->base_freq > 1.0e6f) return MEL_ERR_INVALID;
    if (!mel_isfinite(patch->duration_s) || patch->duration_s <= 0.0f ||
        patch->duration_s > 30.0f) return MEL_ERR_INVALID;
    if (!mel_isfinite(patch->gain) || patch->gain < 0.0f ||
        patch->gain > 4.0f) return MEL_ERR_INVALID;
    if (!mel_isfinite(patch->brightness) || patch->brightness < 0.0f ||
        patch->brightness > 1.0f) return MEL_ERR_INVALID;
    if (!mel_isfinite(patch->decay) || patch->decay < 0.01f ||
        patch->decay > 200.0f) return MEL_ERR_INVALID;
    if (!mel_isfinite(patch->attack_s) || patch->attack_s < 0.0f ||
        patch->attack_s > 2.0f) return MEL_ERR_INVALID;
    switch (patch->kind) {
        case MEL_PATCH_MODAL:
            if (patch->params.modal.partial_count < 1u ||
                patch->params.modal.partial_count > MEL_MAX_PARTIALS ||
                !mel_isfinite(patch->params.modal.stretch) ||
                patch->params.modal.stretch < -2.0f ||
                patch->params.modal.stretch > 2.0f)
                return MEL_ERR_INVALID;
            break;
        case MEL_PATCH_TRANSIENT:
            if (!mel_isfinite(patch->params.transient.sweep) ||
                patch->params.transient.sweep < 0.0f ||
                patch->params.transient.sweep > 1.0f ||
                !mel_isfinite(patch->params.transient.shimmer) ||
                patch->params.transient.shimmer < 0.0f ||
                patch->params.transient.shimmer > 2.0f)
                return MEL_ERR_INVALID;
            break;
        case MEL_PATCH_FM:
            if (!mel_isfinite(patch->params.fm.ratio) ||
                patch->params.fm.ratio < 0.0f ||
                patch->params.fm.ratio > 64.0f ||
                !mel_isfinite(patch->params.fm.index) ||
                patch->params.fm.index < 0.0f ||
                patch->params.fm.index > 32.0f)
                return MEL_ERR_INVALID;
            break;
        case MEL_PATCH_SAMPLE:
            if (patch->params.sample.sample_id == 0) return MEL_ERR_INVALID;
            break;
        case MEL_PATCH_CUSTOM:
            if (!patch->params.custom.generator) return MEL_ERR_INVALID;
            for (uint32_t i = 0; i < MEL_GENERATOR_STATE_SIZE; ++i) {
                if (!mel_isfinite(patch->params.custom.state[i]))
                    return MEL_ERR_INVALID;
            }
            break;
        default:
            break;
    }
    return MEL_OK;
}

void mel_event_init(mel_event *event, uint32_t patch_id) {
    if (!event) return;
    memset(event, 0, sizeof(*event));
    event->type = MEL_EVENT_PLAY;
    event->patch_id = patch_id;
    event->velocity = 1.0f;
    event->pitch = 1.0f;
    event->decay_scale = 1.0f;
    event->gain_scale = 1.0f;
}

void mel_event_init_play(mel_event *event, uint32_t patch_id, float velocity,
                         float pitch, int32_t priority, uint32_t bus,
                         uint32_t flags, uint32_t seed, uint64_t timestamp_ns) {
    mel_event_init(event, patch_id);
    if (!event) return;
    event->velocity = velocity;
    event->pitch = pitch;
    event->priority = priority;
    event->bus = bus;
    event->flags = flags;
    event->seed = seed;
    event->timestamp_ns = timestamp_ns;
}

void mel_event_set_modulation(mel_event *event, float brightness_delta,
                              float decay_scale, float gain_scale) {
    if (!event) return;
    event->brightness_delta = mel_isfinite(brightness_delta)
        ? mel_clampf(brightness_delta, -1.0f, 1.0f) : 0.0f;
    event->decay_scale = mel_isfinite(decay_scale) && decay_scale > 0.0f
        ? mel_clampf(decay_scale, 0.05f, 8.0f) : 1.0f;
    event->gain_scale = mel_isfinite(gain_scale)
        ? mel_clampf(gain_scale, 0.0f, 8.0f) : 1.0f;
}

float mel_sanitize_control_value(uint32_t control, float value) {
    if (!mel_isfinite(value)) value = 0.0f;
    if (control == MEL_CONTROL_MASTER_GAIN)
        return mel_clampf(value, 0.0f, 8.0f);
    return mel_clampf(value, 0.0f, 1.0f);
}

float mel_event_decay_scale(const mel_event *event) {
    if (!mel_isfinite(event->decay_scale) || event->decay_scale <= 0.0f)
        return 1.0f;
    return mel_clampf(event->decay_scale, 0.05f, 8.0f);
}

float mel_event_gain_scale(const mel_event *event) {
    if (!mel_isfinite(event->gain_scale)) return 1.0f;
    return mel_clampf(event->gain_scale, 0.0f, 8.0f);
}

int mel_internal_validate_event(const mel_event *event) {
    if (!event || event->type != MEL_EVENT_PLAY) return MEL_ERR_INVALID;
    if (event->bus >= MEL_BUS_COUNT) return MEL_ERR_INVALID;
    if ((event->flags & ~(MEL_EVENT_FLAG_HIGH_PRIORITY |
                          MEL_EVENT_FLAG_SPATIAL)) != 0)
        return MEL_ERR_INVALID;
    return MEL_OK;
}

mel_patch *mel_find_patch(mel_runtime *runtime, uint32_t id) {
    if (!runtime) return NULL;
    for (uint32_t i = 0; i < runtime->patch_count; ++i) {
        if (runtime->patches[i].id == id) return &runtime->patches[i];
    }
    return NULL;
}

MEL_INTERNAL_API const mel_patch *mel_find_patch_const(
    const mel_runtime *runtime, uint32_t id) {
    if (!runtime) return NULL;
    for (uint32_t i = 0; i < runtime->patch_count; ++i) {
        if (runtime->patches[i].id == id) return &runtime->patches[i];
    }
    return NULL;
}

const mel_sample *mel_find_sample(const mel_runtime *runtime, uint32_t id) {
    if (!runtime) return NULL;
    for (uint32_t i = 0; i < runtime->sample_count; ++i) {
        if (runtime->samples[i].id == id) return &runtime->samples[i];
    }
    return NULL;
}
