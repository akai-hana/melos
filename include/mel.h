/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Melos - dependency-free procedural synthesis, sample playback, adaptive
 * score, and stereo mixing runtime.
 *
 * The core owns bounded synthesis voices, deterministic DSP primitives, a
 * sample-clocked score engine, bounded event intake, continuous control
 * smoothing, configurable effects, and a safe stereo mix. It has no dependency
 * on Echeia, Steam Audio, a host application, raylib, or an OS audio backend.
 *
 * All setup functions (create, register_patch, register_sample,
 * configure_score, configure_effects) run before rendering starts on the
 * owner thread. During rendering, mel_runtime_render() is allocation-free,
 * lock-free, I/O-free, logging-free, and bounded by the configured voice and
 * event limits. Events are posted from one producer thread through a bounded
 * lock-free SPSC ring; continuous controls use atomic snapshots.
 *
 * The public C API uses the mel_/MEL_ prefix and mel_* type names.
 */
#ifndef MEL_H
#define MEL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MEL_VERSION_MAJOR 0
#define MEL_VERSION_MINOR 2
#define MEL_VERSION_PATCH 0
#define MEL_VERSION_STRING "0.2.0"
#define MEL_ABI_VERSION 2u

/* Fixed-capacity limits. Every limit may be overridden by the build system
 * with a matching -D definition before including this header; the internal
 * implementation is compiled against the same definitions. Use
 * mel_get_limits() to query the limits of the linked library at runtime. */
#ifndef MEL_MAX_VOICES
#define MEL_MAX_VOICES 64u
#endif
#ifndef MEL_MAX_PATCHES
#define MEL_MAX_PATCHES 16u
#endif
#ifndef MEL_MAX_SAMPLES
#define MEL_MAX_SAMPLES 8u
#endif
#ifndef MEL_MAX_LAYERS
#define MEL_MAX_LAYERS 8u
#endif
#ifndef MEL_MAX_PARTIALS
#define MEL_MAX_PARTIALS 4u
#endif
#ifndef MEL_MAX_EVENT_PARAMS
#define MEL_MAX_EVENT_PARAMS 4u
#endif
#ifndef MEL_MAX_STEPS
#define MEL_MAX_STEPS 32u
#endif
#ifndef MEL_GENERATOR_STATE_SIZE
#define MEL_GENERATOR_STATE_SIZE 4u
#endif
#ifndef MEL_EVENT_QUEUE_CAPACITY
#define MEL_EVENT_QUEUE_CAPACITY 256u
#endif
#ifndef MEL_PENDING_EVENTS
#define MEL_PENDING_EVENTS 128u
#endif
#ifndef MEL_DRAIN_BUDGET
#define MEL_DRAIN_BUDGET 64u
#endif
#ifndef MEL_SAMPLE_RATE_MIN
#define MEL_SAMPLE_RATE_MIN 8000u
#endif
#ifndef MEL_SAMPLE_RATE_MAX
#define MEL_SAMPLE_RATE_MAX 192000u
#endif
#ifndef MEL_DEFAULT_BLOCK_FRAMES
#define MEL_DEFAULT_BLOCK_FRAMES 64u
#endif

#define MEL_EVENT_FLAG_DUCK_MUSIC (1u << 0)
#define MEL_EVENT_FLAG_HIGH_PRIORITY (1u << 1)
#define MEL_EVENT_FLAG_MUSIC (1u << 2)
#define MEL_EVENT_FLAG_SPATIAL (1u << 3)
#define MEL_PATCH_FLAG_MUSIC (1u << 0)

typedef struct mel_runtime mel_runtime;

typedef enum mel_result {
    MEL_OK = 0,
    MEL_ERR_INVALID = -1,
    MEL_ERR_FULL = -2,
    MEL_ERR_UNSUPPORTED = -3
} mel_result;

typedef enum mel_patch_kind {
    MEL_PATCH_MODAL = 1,  /* inharmonic partial/resonator bank */
    MEL_PATCH_IMPACT = 2, /* noisy transient + inharmonic shimmer + click */
    MEL_PATCH_FM = 3,     /* frequency-modulated carrier with ratio/index */
    MEL_PATCH_TONE = 4,   /* oscillator/subtractive tone */
    MEL_PATCH_NOISE = 5,  /* deterministic filtered noise burst */
    MEL_PATCH_SAMPLE = 6, /* pre-decoded sample playback */
    MEL_PATCH_CUSTOM = 7  /* host-supplied mel_generator_fn */
} mel_patch_kind;

/* Score layer roles. They select built-in musical register/articulation
 * behavior for the built-in score; custom sequencing can ignore them or use
 * the step callback. */
typedef enum mel_layer_role {
    MEL_LAYER_BASS = 0,
    MEL_LAYER_ARP = 1,
    MEL_LAYER_PAD = 2,
    MEL_LAYER_PERC = 3
} mel_layer_role;

/* Continuous controls. ENERGY and MOD_1..3 are application-defined modulation
 * buses; the built-in score interprets ENERGY as layer energy/gating and
 * MOD_1..3 as timbral/rhythmic modulators. MASTER_GAIN and MUSIC_GAIN are the
 * standard mix controls. Applications map their own concepts onto these
 * neutral control buses. */
typedef enum mel_control_id {
    MEL_CONTROL_ENERGY = 0,
    MEL_CONTROL_MOD_1 = 1,
    MEL_CONTROL_MOD_2 = 2,
    MEL_CONTROL_MOD_3 = 3,
    MEL_CONTROL_MASTER_GAIN = 4,
    MEL_CONTROL_MUSIC_GAIN = 5,
    MEL_CONTROL_COUNT = 6
} mel_control_id;

typedef enum mel_event_type {
    MEL_EVENT_PLAY = 1,
    MEL_EVENT_DUCK = 2
} mel_event_type;

/* Optional custom generator callback for MEL_PATCH_CUSTOM. Runs on the render
 * thread and must be allocation-free, lock-free, I/O-free, finite, and
 * bounded. `state` is per-voice scratch initialized from
 * patch.generator_state. The runtime applies the voice envelope, patch gain,
 * and event velocity after the callback returns. */
typedef void (*mel_generator_fn)(void *user, float *state, float age_s,
                                 float dt, float sample_rate, float pitch,
                                 float velocity, float *out_l, float *out_r);

/* Optional score step callback. Called on the render thread after built-in layer
 * triggers for each score step, including when no built-in layers are
 * configured. Must obey the same real-time rules as the render path; use it
 * for deterministic automation/control changes, not for I/O or allocation. */
typedef void (*mel_step_callback)(void *user, uint64_t step, uint32_t bar,
                                  uint32_t step_in_bar);

typedef struct mel_patch {
    uint32_t id;
    uint32_t kind;          /* mel_patch_kind */
    uint32_t flags;         /* MEL_PATCH_FLAG_MUSIC, etc. */
    uint32_t sample_id;     /* for MEL_PATCH_SAMPLE */
    uint32_t partial_count; /* 1..MEL_MAX_PARTIALS for MEL_PATCH_MODAL */
    float base_freq;        /* Hz */
    float duration_s;       /* nominal lifetime */
    float gain;             /* linear patch gain */
    float brightness;       /* 0..1 spectral edge / noise mix */
    float decay;            /* decay rate multiplier */
    float ratio;            /* FM ratio / inharmonic ratio / detune */
    float index;            /* FM index / shimmer / sweep amount */
    float attack_s;
    uint32_t seed;
    mel_generator_fn generator;       /* MEL_PATCH_CUSTOM only; may be NULL */
    void *generator_user;               /* passed to generator */
    float generator_state[MEL_GENERATOR_STATE_SIZE]; /* initial per-voice state */
} mel_patch;

typedef struct mel_sample {
    uint32_t id;
    const float *samples;   /* interleaved float32; owned by caller */
    uint32_t frames;
    uint32_t channels;      /* 1 or 2 */
    uint32_t sample_rate;
    uint32_t loop;
    uint32_t loop_start;
    uint32_t loop_end;      /* exclusive; 0 means frames */
} mel_sample;

typedef struct mel_event {
    uint32_t type;          /* mel_event_type */
    uint32_t patch_id;
    uint32_t seed;
    uint32_t flags;
    uint64_t timestamp_ns;  /* 0 immediate, else host monotonic time */
    float velocity;         /* 0..2, default 1 */
    float pitch;            /* frequency/playback-rate multiplier, default 1 */
    float position[3];      /* reserved for optional spatial post modules */
    /* Synthesis modulation: params[0] brightness delta (-1..1),
     * params[1] decay multiplier (>0), params[2] gain multiplier (>0),
     * params[3] reserved. DUCK events use params[0] depth, params[1]
     * release seconds (0 means preset defaults). */
    float params[MEL_MAX_EVENT_PARAMS];
    int32_t priority;       /* higher wins voice stealing */
} mel_event;

typedef struct mel_layer_config {
    uint32_t patch_id;
    uint32_t role;          /* mel_layer_role */
    uint32_t step_mask;     /* pattern A; bits 0..steps-1, up to MEL_MAX_STEPS */
    uint32_t steps;         /* pattern length 1..MEL_MAX_STEPS; 0 => 16 */
    float gain;
    float base_freq;
    float min_energy;       /* layer enters when ENERGY reaches this value */
    uint32_t pattern_b_mask;      /* optional pattern B; 0 disables B */
    uint32_t pattern_b_every_bars;/* 0 disables B; N alternates every N bars */
} mel_layer_config;

typedef struct mel_effects_config {
    float delay_time_s;
    float delay_feedback;
    float delay_mix;
    float chorus_depth_s;   /* 0 disables */
    float chorus_mix;
    float drive;            /* 1 = linear, >1 soft drive */
    float duck_depth;       /* 0..1 music attenuation during duck */
    float duck_release_s;
    float music_gain;
    float sfx_gain;
    float compressor_threshold; /* linear amplitude, <=0 disables */
    float compressor_ratio;     /* >=1; 1 bypasses */
} mel_effects_config;

typedef struct mel_runtime_config {
    uint32_t max_voices;       /* 1..MEL_MAX_VOICES */
    uint32_t max_music_voices; /* 0 => max_voices / 2, clamped to max_voices */
    uint32_t seed;
    uint32_t sample_rate;      /* used when create's sample_rate arg is 0 */
    float master_gain;
    float control_smoothing_s; /* 0 => 0.03 s default */
    mel_step_callback step_callback; /* optional; NULL disables */
    void *step_user;
} mel_runtime_config;

typedef struct mel_runtime_stats {
    uint64_t dropped_events;
    uint64_t rendered_frames;
    uint64_t score_step;
    uint64_t dropped_voices;
    uint32_t active_voices;
    uint32_t pending_events;
    uint32_t dropped_future_events;
} mel_runtime_stats;

/* Runtime query of the fixed limits this library was compiled with. */
typedef struct mel_limits {
    uint32_t abi_version;
    uint32_t max_voices;
    uint32_t max_patches;
    uint32_t max_samples;
    uint32_t max_layers;
    uint32_t max_partials;
    uint32_t max_event_params;
    uint32_t max_steps;
    uint32_t event_queue_capacity;
    uint32_t pending_events;
    uint32_t drain_budget;
    uint32_t sample_rate_min;
    uint32_t sample_rate_max;
    uint32_t default_block_frames;
} mel_limits;

void mel_get_limits(mel_limits *limits);
void mel_runtime_config_default(mel_runtime_config *config);
void mel_patch_default(mel_patch *patch);
void mel_effects_config_default(mel_effects_config *config);

mel_runtime *mel_runtime_create(const mel_runtime_config *config,
                                uint32_t sample_rate, char *err,
                                size_t err_cap);
void mel_runtime_destroy(mel_runtime *runtime);
uint32_t mel_runtime_sample_rate(const mel_runtime *runtime);
uint32_t mel_runtime_max_voices(const mel_runtime *runtime);

int mel_runtime_register_patch(mel_runtime *runtime,
                               const mel_patch *patch);
int mel_runtime_register_sample(mel_runtime *runtime,
                                const mel_sample *sample);
int mel_runtime_configure_score(mel_runtime *runtime, float bpm,
                                uint32_t beats_per_bar,
                                uint32_t steps_per_beat,
                                const mel_layer_config *layers,
                                uint32_t layer_count);
int mel_runtime_configure_effects(mel_runtime *runtime,
                                  const mel_effects_config *effects);

/* Single-producer event intake. Returns MEL_OK, MEL_ERR_INVALID, or
 * MEL_ERR_FULL (ring full; dropped_events is incremented immediately). */
int mel_runtime_post_event(mel_runtime *runtime, const mel_event *event);
int mel_runtime_play(mel_runtime *runtime, uint32_t patch_id, float velocity,
                     float pitch, int32_t priority, uint32_t flags,
                     uint32_t seed, uint64_t timestamp_ns);

/* Atomic continuous controls (any producer thread; render smooths value). */
void mel_runtime_set_control(mel_runtime *runtime, uint32_t control,
                             float value);
float mel_runtime_get_control(const mel_runtime *runtime, uint32_t control);

/* Lifecycle controls, safe to call between/alongside renders. Pause freezes
 * the score and fades new musical triggers while tails ring out. Resume
 * advances from the deliberate score position without catch-up and discards
 * stale queued events. Reset clears voices, pending events, score position,
 * patterns/seeds, and restarts the score on the next render. */
void mel_runtime_set_paused(mel_runtime *runtime, int paused);
int mel_runtime_is_paused(const mel_runtime *runtime);
void mel_runtime_reset(mel_runtime *runtime, uint32_t seed);
void mel_runtime_duck(mel_runtime *runtime, float depth, float seconds);

/* Render one block into interleaved stereo float32 (`frames * 2` samples).
 * frames == 0 with out == NULL is an event-drain call that advances no
 * timeline. anchor_ns maps event timestamp_ns to sample offsets relative to
 * frame_index; passing 0 treats all non-zero timestamps as due now. An event
 * with timestamp_ns == 0 is immediate at offset 0. Late (past) events apply at
 * the current block start; far-future events are retained in the bounded
 * pending array across blocks. Returns MEL_OK or MEL_ERR_INVALID. */
int mel_runtime_render(mel_runtime *runtime, float *out, uint32_t frames,
                       uint64_t frame_index, uint64_t anchor_ns,
                       float master_gain);

/* Render dry, per-voice mono spatial sources into caller-provided planar
 * buffers (`max_sources * frames`, source s at `dry + s * frames`) and the
 * non-spatial stereo buses into `stereo_2d` (`frames * 2` interleaved). This
 * is the contract for an optional spatial post module (such as Steam Audio):
 * spatial sources stay mono and dry until that module, while music/UI buses
 * bypass spatialization. MEL_EVENT_FLAG_SPATIAL voices are excluded from
 * stereo_2d; non-spatial sources and music are included. source_info[s] works
 * only for that block; zeroed fields mean no source. max_sources is capped at
 * MEL_MAX_VOICES. Returns number of spatial sources written (>= 0), or
 * MEL_ERR_INVALID. Does not allocate or lock. */
typedef struct mel_source_block {
    uint32_t voice_index;
    uint32_t patch_id;
    uint32_t flags;
    float position[3];
    float gain;
} mel_source_block;

int mel_runtime_render_buses(mel_runtime *runtime, float *stereo_2d,
                             float *dry_mono, uint32_t max_sources,
                             mel_source_block *source_info, uint32_t frames,
                             uint64_t frame_index, uint64_t anchor_ns,
                             float master_gain);

/* Diagnostics; audio-thread counters are published atomically. */
void mel_runtime_get_stats(const mel_runtime *runtime,
                           mel_runtime_stats *stats);
float mel_runtime_current_voice_level(const mel_runtime *runtime,
                                      uint32_t voice_index);

#ifdef __cplusplus
}
#endif

#endif
