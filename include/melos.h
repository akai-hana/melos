/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Melos - dependency-free procedural synthesis, adaptive score, and
 * non-spatial mixing runtime.
 *
 * The core owns fixed-capacity synthesis voices, deterministic DSP primitives,
 * a sample-clocked score engine, bounded event intake, continuous control
 * smoothing, and a safe stereo mix. It has no dependency on Echeia, Steam
 * Audio, Polychroma, raylib, or an OS audio backend.
 *
 * All setup functions (create, register_patch, register_sample,
 * configure_score, configure_effects) run before rendering starts on the
 * owner thread. During rendering, melos_runtime_render() is allocation-free,
 * lock-free, I/O-free, logging-free, and bounded by the configured voice and
 * event limits. Events are posted from one producer thread through a bounded
 * lock-free SPSC ring; continuous controls use atomic snapshots.
 */
#ifndef MELOS_H
#define MELOS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MELOS_VERSION_MAJOR 0
#define MELOS_VERSION_MINOR 1
#define MELOS_VERSION_PATCH 0
#define MELOS_VERSION_STRING "0.1.0"
#define MELOS_ABI_VERSION 1u
#define MELOS_MAX_VOICES 64u
#define MELOS_MAX_PATCHES 16u
#define MELOS_MAX_SAMPLES 8u
#define MELOS_MAX_LAYERS 8u
#define MELOS_MAX_PARTIALS 4u
#define MELOS_MAX_EVENT_PARAMS 4u
#define MELOS_EVENT_QUEUE_CAPACITY 256u
#define MELOS_PENDING_EVENTS 128u
#define MELOS_DRAIN_BUDGET 64u
#define MELOS_SAMPLE_RATE_MIN 8000u
#define MELOS_SAMPLE_RATE_MAX 192000u
#define MELOS_DEFAULT_BLOCK_FRAMES 64u
#define MELOS_EVENT_FLAG_DUCK_MUSIC (1u << 0)
#define MELOS_EVENT_FLAG_URGENT (1u << 1)
#define MELOS_EVENT_FLAG_MUSIC (1u << 2)
#define MELOS_EVENT_FLAG_SPATIAL (1u << 3)
#define MELOS_PATCH_FLAG_MUSIC (1u << 0)

typedef struct melos_runtime melos_runtime;

typedef enum melos_result {
    MELOS_OK = 0,
    MELOS_ERR_INVALID = -1,
    MELOS_ERR_FULL = -2,
    MELOS_ERR_UNSUPPORTED = -3
} melos_result;

typedef enum melos_patch_kind {
    MELOS_PATCH_MODAL = 1,    /* inharmonic partial/resonator bank */
    MELOS_PATCH_FREEZE = 2,   /* impact noise + icy shimmer + short tail */
    MELOS_PATCH_FM_BUZZ = 3,  /* descending FM carrier with buzz/index */
    MELOS_PATCH_TONE = 4,     /* subtractive/oscillator tone for score layers */
    MELOS_PATCH_NOISE = 5,    /* deterministic filtered noise burst */
    MELOS_PATCH_SAMPLE = 6    /* pre-decoded sample playback */
} melos_patch_kind;

typedef enum melos_layer_role {
    MELOS_LAYER_SUB = 0,
    MELOS_LAYER_ARP = 1,
    MELOS_LAYER_PAD = 2,
    MELOS_LAYER_PERC = 3
} melos_layer_role;

typedef enum melos_control_id {
    MELOS_CONTROL_INTENSITY = 0,
    MELOS_CONTROL_HOOK_TENSION = 1,
    MELOS_CONTROL_COMBAT = 2,
    MELOS_CONTROL_SPEED = 3,
    MELOS_CONTROL_MASTER_GAIN = 4,
    MELOS_CONTROL_MUSIC_GAIN = 5,
    MELOS_CONTROL_COUNT = 6
} melos_control_id;

typedef enum melos_event_type {
    MELOS_EVENT_PLAY = 1,
    MELOS_EVENT_DUCK = 2
} melos_event_type;

typedef struct melos_patch {
    uint32_t id;
    uint32_t kind;          /* melos_patch_kind */
    uint32_t flags;         /* MELOS_PATCH_FLAG_MUSIC, etc. */
    uint32_t sample_id;     /* for MELOS_PATCH_SAMPLE */
    uint32_t partial_count; /* 1..MELOS_MAX_PARTIALS for MODAL */
    float base_freq;        /* Hz */
    float duration_s;       /* nominal lifetime */
    float gain;             /* linear patch gain */
    float brightness;       /* 0..1 spectral edge / noise mix */
    float decay;            /* decay rate multiplier */
    float ratio;            /* FM ratio / inharmonic ratio / detune */
    float index;            /* FM index / shimmer / sweep amount */
    float attack_s;
    uint32_t seed;
} melos_patch;

typedef struct melos_sample {
    uint32_t id;
    const float *samples;   /* interleaved float32; owned by caller */
    uint32_t frames;
    uint32_t channels;      /* 1 or 2 */
    uint32_t sample_rate;
    uint32_t loop;
    uint32_t loop_start;
    uint32_t loop_end;      /* exclusive; 0 means frames */
} melos_sample;

typedef struct melos_event {
    uint32_t type;          /* melos_event_type */
    uint32_t patch_id;
    uint32_t seed;
    uint32_t flags;
    uint64_t timestamp_ns;  /* 0 immediate, else ech_now_ns/monotonic time */
    float velocity;         /* 0..2, default 1 */
    float pitch;            /* frequency/playback-rate multiplier, default 1 */
    float position[3];      /* reserved for optional spatial post modules */
    /* Synthesis modulation: params[0] brightness delta (-1..1),
     * params[1] decay multiplier (>0), params[2] gain multiplier (>0),
     * params[3] reserved. DUCK events use params[0] depth, params[1]
     * release seconds (0 means preset defaults). */
    float params[MELOS_MAX_EVENT_PARAMS];
    int32_t priority;       /* higher wins voice stealing */
} melos_event;

typedef struct melos_layer_config {
    uint32_t patch_id;
    uint32_t role;          /* melos_layer_role */
    uint32_t step_mask;     /* low 16 bits pattern for 16-step patterns */
    uint32_t steps;         /* pattern length, default 16 */
    float gain;
    float base_freq;
    float min_intensity;    /* layer enters when intensity reaches this */
} melos_layer_config;

typedef struct melos_effects_config {
    float delay_time_s;
    float delay_feedback;
    float delay_mix;
    float chorus_depth_s;   /* 0 disables */
    float chorus_mix;
    float drive;            /* 1 = linear, >1 soft drive */
    float duck_depth;       /* 0..1 music attenuation during SFX duck */
    float duck_release_s;
    float music_gain;
    float sfx_gain;
} melos_effects_config;

typedef struct melos_runtime_config {
    uint32_t max_voices;       /* 1..MELOS_MAX_VOICES */
    uint32_t max_music_voices; /* 0 => max_voices / 2, clamped to max_voices */
    uint32_t seed;
    uint32_t sample_rate;      /* used when create's sample_rate arg is 0 */
    float master_gain;
    float control_smoothing_s; /* 0 => 0.03 s default */
} melos_runtime_config;

typedef struct melos_runtime_stats {
    uint64_t dropped_events;
    uint64_t rendered_frames;
    uint64_t score_step;
    uint64_t dropped_voices;
    uint32_t active_voices;
    uint32_t pending_events;
    uint32_t dropped_future_events;
} melos_runtime_stats;

void melos_runtime_config_default(melos_runtime_config *config);
void melos_patch_default(melos_patch *patch);
void melos_effects_config_default(melos_effects_config *config);

melos_runtime *melos_runtime_create(const melos_runtime_config *config,
                                    uint32_t sample_rate, char *err,
                                    size_t err_cap);
void melos_runtime_destroy(melos_runtime *runtime);
uint32_t melos_runtime_sample_rate(const melos_runtime *runtime);
uint32_t melos_runtime_max_voices(const melos_runtime *runtime);

int melos_runtime_register_patch(melos_runtime *runtime,
                                 const melos_patch *patch);
int melos_runtime_register_sample(melos_runtime *runtime,
                                  const melos_sample *sample);
int melos_runtime_configure_score(melos_runtime *runtime, float bpm,
                                  uint32_t beats_per_bar,
                                  uint32_t steps_per_beat,
                                  const melos_layer_config *layers,
                                  uint32_t layer_count);
int melos_runtime_configure_effects(melos_runtime *runtime,
                                    const melos_effects_config *effects);

/* Single-producer event intake. Returns MELOS_OK, MELOS_ERR_INVALID, or
 * MELOS_ERR_FULL (ring full; dropped_events is incremented immediately). */
int melos_runtime_post_event(melos_runtime *runtime,
                             const melos_event *event);
int melos_runtime_play(melos_runtime *runtime, uint32_t patch_id,
                       float velocity, float pitch, int32_t priority,
                       uint32_t flags, uint32_t seed, uint64_t timestamp_ns);

/* Atomic continuous controls (any producer thread; render smooths value). */
void melos_runtime_set_control(melos_runtime *runtime, uint32_t control,
                               float value);
float melos_runtime_get_control(const melos_runtime *runtime,
                                uint32_t control);

/* Lifecycle controls, safe to call between/alongside renders. Pause freezes
 * the score and fades new musical triggers while tails ring out. Resume
 * advances from the deliberate score position without catch-up and discards
 * stale queued events. Reset clears voices, pending events, score position,
 * patterns/seeds, and restarts the score on the next render. */
void melos_runtime_set_paused(melos_runtime *runtime, int paused);
int melos_runtime_is_paused(const melos_runtime *runtime);
void melos_runtime_reset(melos_runtime *runtime, uint32_t seed);
void melos_runtime_duck(melos_runtime *runtime, float depth, float seconds);

/* Render one block into interleaved stereo float32 (`frames * 2` samples).
 * frames == 0 with out == NULL is an event-drain call that advances no
 * timeline. anchor_ns maps event timestamp_ns to sample offsets relative to
 * frame_index; passing 0 treats all non-zero timestamps as due now. An event
 * with timestamp_ns == 0 is immediate at offset 0. Late (past) events apply at
 * the current block start; far-future events are retained in the bounded
 * pending array across blocks. Returns MELOS_OK or MELOS_ERR_INVALID. */
int melos_runtime_render(melos_runtime *runtime, float *out, uint32_t frames,
                         uint64_t frame_index, uint64_t anchor_ns,
                         float master_gain);

/* Render dry, per-voice mono spatial sources into caller-provided planar
 * buffers (`max_sources * frames`, source s at `dry + s * frames`) and the
 * non-spatial stereo buses into `stereo_2d` (`frames * 2` interleaved). This
 * is the contract for an optional spatial post module (such as Steam Audio):
 * spatial sources stay mono and dry until that module, while music/UI buses
 * bypass spatialization. `MELOS_EVENT_FLAG_SPATIAL` voices are excluded from
 * `stereo_2d`; non-spatial SFX and music are included. `source_info[s]` works
 * only for that block; zeroed fields mean no source. `max_sources` is capped
 * at MELOS_MAX_VOICES. Returns number of spatial sources written (>= 0), or
 * MELOS_ERR_INVALID. Does not allocate or lock. */
typedef struct melos_source_block {
    uint32_t voice_index;
    uint32_t patch_id;
    uint32_t flags;
    float position[3];
    float gain;
} melos_source_block;

int melos_runtime_render_buses(melos_runtime *runtime, float *stereo_2d,
                               float *dry_mono, uint32_t max_sources,
                               melos_source_block *source_info,
                               uint32_t frames, uint64_t frame_index,
                               uint64_t anchor_ns, float master_gain);

/* Diagnostics; audio-thread counters are published atomically. */
void melos_runtime_get_stats(const melos_runtime *runtime,
                             melos_runtime_stats *stats);
float melos_runtime_current_voice_level(const melos_runtime *runtime,
                                        uint32_t voice_index);

#ifdef __cplusplus
}
#endif

#endif
