/* SPDX-License-Identifier: MPL-2.0 */
#ifndef MEL_INTERNAL_H
#define MEL_INTERNAL_H

#include "mel.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#define MEL_PATCH_SLOTS MEL_MAX_PATCHES
#define MEL_SAMPLE_SLOTS MEL_MAX_SAMPLES
#define MEL_LAYER_SLOTS MEL_MAX_LAYERS

_Static_assert(MEL_EVENT_QUEUE_CAPACITY >= 2u &&
               (MEL_EVENT_QUEUE_CAPACITY & (MEL_EVENT_QUEUE_CAPACITY - 1u)) == 0u,
               "MEL_EVENT_QUEUE_CAPACITY must be a power of two");
_Static_assert(MEL_MAX_VOICES > 0u, "MEL_MAX_VOICES must be positive");
_Static_assert(MEL_MAX_PARTIALS > 0u, "MEL_MAX_PARTIALS must be positive");
_Static_assert(MEL_MAX_STEPS <= 32u, "MEL_MAX_STEPS cannot exceed 32");
_Static_assert(MEL_MAX_EVENT_PARAMS >= 3u,
               "MEL_MAX_EVENT_PARAMS must be at least 3");
#define MEL_DELAY_MAX_SAMPLES 192001u
#define MEL_CHORUS_MAX_SAMPLES 4096u
#define MEL_EVENT_MASK (MEL_EVENT_QUEUE_CAPACITY - 1u)
#define MEL_DENORMAL_FLOOR 1.0e-30f
#define MEL_PRIORITY_MUSIC (-1000)

typedef struct mel_queued_event {
    mel_event event;
    uint32_t generation;
    uint32_t epoch;
} mel_queued_event;

typedef struct mel_pending_event {
    mel_event event;
    uint64_t target_frame;
} mel_pending_event;

typedef struct mel_voice {
    int active;
    int music;
    int spatial;
    uint32_t patch_id;
    uint32_t kind;
    uint32_t flags;
    uint32_t sample_id;
    const mel_sample *sample;
    uint32_t seed;
    uint32_t rng;
    uint32_t serial;
    int32_t priority;
    float age_s;
    float duration_s;
    float attack_s;
    float gain;
    float velocity;
    float brightness;
    float decay;
    float ratio;
    float index;
    float base_freq;
    float pitch;
    float phase[MEL_MAX_PARTIALS];
    float filter_state;
    float filter_state2;
    float sample_pos;
    float last_l;
    float last_r;
    float position[3];
    int32_t block_source;
    mel_generator_fn generator;
    void *generator_user;
    float generator_state[MEL_GENERATOR_STATE_SIZE];
} mel_voice;

typedef struct mel_layer_slot {
    uint32_t patch_id;
    uint32_t role;
    uint32_t step_mask;
    uint32_t steps;
    float gain;
    float base_freq;
    float min_energy;
    uint32_t pattern_b_mask;
    uint32_t pattern_b_every_bars;
} mel_layer_slot;

struct mel_runtime {
    uint32_t max_voices;
    uint32_t max_music_voices;
    uint32_t sample_rate;
    uint32_t seed;
    uint32_t local_generation;
    uint32_t local_epoch;
    float master_gain;
    float control_smoothing_s;
    mel_step_callback step_callback;
    void *step_user;

    mel_patch patches[MEL_PATCH_SLOTS];
    uint32_t patch_count;
    mel_sample samples[MEL_SAMPLE_SLOTS];
    uint32_t sample_count;
    mel_layer_slot layers[MEL_LAYER_SLOTS];
    uint32_t layer_count;
    float bpm;
    uint32_t beats_per_bar;
    uint32_t steps_per_beat;
    double step_frames;
    uint32_t next_step;
    double score_frames;
    int score_started;

    mel_effects_config fx;
    int fx_configured;
    float *delay_l;
    float *delay_r;
    uint32_t delay_cap;
    uint32_t delay_pos;
    float *chorus_l;
    float *chorus_r;
    uint32_t chorus_cap;
    uint32_t chorus_pos;
    float chorus_phase;
    float duck_amount;
    float duck_release_s;
    uint32_t duck_seq_local;
    float drive;
    float comp_env;
    float master_smooth;

    mel_voice voices[MEL_MAX_VOICES];
    uint32_t next_serial;
    _Atomic uint32_t active_voice_count;

    _Atomic uint32_t event_tail;
    _Atomic uint32_t event_head;
    mel_queued_event queue[MEL_EVENT_QUEUE_CAPACITY];
    mel_pending_event pending[MEL_PENDING_EVENTS];
    uint32_t pending_count;
    _Atomic uint32_t pending_event_count;

    _Atomic uint32_t control_bits[MEL_CONTROL_COUNT];
    float controls[MEL_CONTROL_COUNT];
    float control_target[MEL_CONTROL_COUNT];
    _Atomic int paused;
    _Atomic uint32_t generation;
    _Atomic uint32_t reset_seed;
    _Atomic uint32_t epoch;
    _Atomic uint32_t duck_request_depth;
    _Atomic uint32_t duck_request_release;
    _Atomic uint32_t duck_seq;

    _Atomic uint64_t dropped_events;
    _Atomic uint64_t rendered_frames;
    _Atomic uint64_t score_step;
    _Atomic uint64_t dropped_voices;
    _Atomic uint32_t dropped_future_events;
};

static inline uint32_t mel_float_bits(float value) {
    union {
        float f;
        uint32_t u;
    } v;
    v.f = value;
    return v.u;
}

static inline float mel_bits_float(uint32_t bits) {
    union {
        float f;
        uint32_t u;
    } v;
    v.u = bits;
    return v.f;
}

static inline float mel_clampf(float value, float lo, float hi) {
    return value < lo ? lo : (value > hi ? hi : value);
}

static inline float mel_sanitize(float value) {
    if (!(value == value)) return 0.0f;
    if (value > 3.402823466e+38f || value < -3.402823466e+38f) return 0.0f;
    if (value > -MEL_DENORMAL_FLOOR && value < MEL_DENORMAL_FLOOR) return 0.0f;
    return value;
}

static inline float mel_rand(uint32_t *state) {
    uint32_t x = *state;
    if (x == 0) x = 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return ((float)(x >> 8) / 16777215.0f) * 2.0f - 1.0f;
}

static inline uint32_t mel_hash_u32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x ? x : 1u;
}

void mel_voice_sample(mel_voice *voice, const mel_sample *sample,
                        uint32_t sample_rate, float dt, float *out_l,
                        float *out_r);

#endif
