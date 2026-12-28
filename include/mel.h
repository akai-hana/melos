/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Melos core - dependency-free procedural synthesis, sample playback, and
 * bounded stereo mixing. Sequencing and effects are optional modules.
 *
 * Threading: setup and render are owned by one thread. After setup,
 * mel_runtime_render()/mel_runtime_render_buses() are allocation-free,
 * lock-free, I/O-free, and bounded by fixed capacities. One producer thread
 * may post events; any thread may update controls or request pause/reset.
 */
#ifndef MEL_H
#define MEL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(MEL_CORE_BUILDING_SHARED)
#    define MEL_API __declspec(dllexport)
#  elif defined(MEL_USING_SHARED)
#    define MEL_API __declspec(dllimport)
#  else
#    define MEL_API
#  endif
#elif defined(MEL_CORE_BUILDING_SHARED) && (defined(__GNUC__) || defined(__clang__))
#  define MEL_API __attribute__((visibility("default")))
#else
#  define MEL_API
#endif

#define MEL_VERSION_MAJOR 1
#define MEL_VERSION_MINOR 0
#define MEL_VERSION_PATCH 1
#define MEL_VERSION_STRING "1.0.1"
#define MEL_ABI_VERSION 3u

/* Fixed compile-time capacities. Override with matching -D definitions when
 * compiling both the library and consumers; query the linked build with
 * mel_get_limits(). Changing any capacity is ABI-affecting. */
#ifndef MEL_MAX_VOICES
#define MEL_MAX_VOICES 64u
#endif
#ifndef MEL_MAX_PATCHES
#define MEL_MAX_PATCHES 16u
#endif
#ifndef MEL_MAX_SAMPLES
#define MEL_MAX_SAMPLES 8u
#endif
#ifndef MEL_MAX_PARTIALS
#define MEL_MAX_PARTIALS 4u
#endif
#ifndef MEL_MAX_STEPS
#define MEL_MAX_STEPS 32u
#endif
#ifndef MEL_MAX_TRACKS
#define MEL_MAX_TRACKS 8u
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

#define MEL_BUS_COUNT 2u
#define MEL_CONTROL_SLOTS 8u
#define MEL_DEFAULT_MAX_VOICES 32u
#define MEL_DEFAULT_SAMPLE_RATE 48000u
#define MEL_DEFAULT_CONTROL_SMOOTHING_S 0.03f

#define MEL_EVENT_FLAG_HIGH_PRIORITY (1u << 0)
#define MEL_EVENT_FLAG_SPATIAL (1u << 1)
#define MEL_PATCH_FLAG_SPATIAL (1u << 0)

typedef struct mel_runtime mel_runtime;

/* Return codes. MEL_ERR_INVALID and MEL_ERR_FULL are recoverable. */
typedef enum mel_result {
    MEL_OK = 0,
    MEL_ERR_INVALID = -1,     /* invalid argument/config */
    MEL_ERR_FULL = -2,        /* bounded capacity exhausted or out of memory */
    MEL_ERR_UNSUPPORTED = -3  /* optional feature unavailable */
} mel_result;

/* Patch algorithm selector. The matching member of mel_patch_params must be
 * initialized for every kind except SAMPLE, whose sample_id must be non-zero. */
typedef enum mel_patch_kind {
    MEL_PATCH_MODAL = 1,     /* inharmonic partial bank */
    MEL_PATCH_TRANSIENT = 2, /* filtered noisy transient */
    MEL_PATCH_FM = 3,        /* frequency-modulated carrier */
    MEL_PATCH_TONE = 4,      /* oscillator with simple filter */
    MEL_PATCH_NOISE = 5,     /* deterministic filtered noise */
    MEL_PATCH_SAMPLE = 6,    /* caller-owned sample playback */
    MEL_PATCH_CUSTOM = 7     /* host generator callback */
} mel_patch_kind;

/* Continuous controls. Master gain is the only reserved control and scales
 * the stereo mix. IDs 1..7 belong to the caller and store a smoothed 0..1
 * value with no built-in DSP effect. */
typedef enum mel_control_id {
    MEL_CONTROL_MASTER_GAIN = 0, /* 0..8, smoothed, initialized from config */
    MEL_CONTROL_COUNT = MEL_CONTROL_SLOTS /* IDs 1..7 are caller-defined */
} mel_control_id;

typedef enum mel_event_type {
    MEL_EVENT_PLAY = 1
} mel_event_type;

/* Custom generator: called on the render thread for each voice sample.
 * Must be allocation-free, lock-free, I/O-free, finite, and bounded. state is
 * per-voice scratch copied from params.custom.state at trigger time. The
 * runtime applies envelope, gain, and velocity after the callback and
 * sanitizes every output sample. */
typedef void (*mel_generator_fn)(void *user, float *state, float age_s,
                                 float dt, float sample_rate, float pitch,
                                 float velocity, float *out_l, float *out_r);

/* Post-mix callback: called once per non-empty rendered stereo block after
 * master gain and before final limiting. Must obey the render-thread rules.
 * The core unconditionally sanitizes and clamps the buffer to [-1,1] after
 * the callback, so custom processing cannot emit non-finite or out-of-range
 * samples. */
typedef void (*mel_post_process_fn)(void *user, float *stereo, uint32_t frames,
                                    uint32_t sample_rate, uint64_t frame_index);

typedef struct mel_modal_params {
    uint32_t partial_count; /* 1..MEL_MAX_PARTIALS */
    float stretch;          /* finite inharmonicity, recommended -2..2 */
} mel_modal_params;
typedef struct mel_transient_params {
    float sweep;   /* 0..1 pitch fall amount */
    float shimmer; /* 0..2 high-partial amount */
} mel_transient_params;
typedef struct mel_fm_params {
    float ratio; /* >=0 modulator ratio, default 0.5 */
    float index; /* >=0 modulation index, default 0 */
} mel_fm_params;
typedef struct mel_sample_params {
    uint32_t sample_id; /* registered mel_sample id, non-zero */
} mel_sample_params;
typedef struct mel_custom_params {
    mel_generator_fn generator; /* required, non-NULL */
    void *user;
    float state[MEL_GENERATOR_STATE_SIZE]; /* finite initial state */
} mel_custom_params;

/* Valid member is selected by mel_patch.kind; validate the full patch with
 * mel_patch_validate() before registering it. */
typedef union mel_patch_params {
    mel_modal_params modal;
    mel_transient_params transient;
    mel_fm_params fm;
    mel_sample_params sample;
    mel_custom_params custom;
} mel_patch_params;

/* Patch registration data. Use mel_patch_init() to obtain valid defaults.
 * Re-registering an existing id replaces that slot; new ids require a free
 * slot. The runtime copies the patch on registration. */
typedef struct mel_patch {
    uint32_t id;       /* non-zero handle; re-registering an id replaces it */
    uint32_t kind;     /* mel_patch_kind */
    uint32_t flags;    /* MEL_PATCH_FLAG_* */
    float base_freq;   /* Hz, finite >0 and <=1e6 */
    float duration_s;  /* seconds, (0,30] */
    float gain;        /* [0,4] */
    float brightness;  /* [0,1] */
    float decay;       /* [0.01,200] */
    float attack_s;    /* [0,2] */
    uint32_t seed;     /* mixed into voice seeds */
    mel_patch_params params; /* member selected by kind */
} mel_patch;

/* Sample registration data. The runtime copies this descriptor but not the
 * audio data: samples must remain alive and unchanged for the runtime life.
 * loop_end == 0 or > frames is clamped to frames; if loop_start >= loop_end,
 * looping is disabled and the full sample range is used. */
typedef struct mel_sample {
    uint32_t id;             /* non-zero handle; re-registering replaces */
    const float *samples;    /* interleaved float32, caller-owned */
    uint32_t frames;         /* >0 */
    uint32_t channels;       /* 1 or 2 */
    uint32_t sample_rate;    /* MEL_SAMPLE_RATE_MIN..MAX */
    uint32_t loop;           /* non-zero enables looping */
    uint32_t loop_start;     /* < loop_end after normalization */
    uint32_t loop_end;       /* exclusive; 0 means frames */
} mel_sample;

/* Voice-triggering event. Use mel_event_init()/mel_event_init_play() and
 * mel_event_set_modulation(). Numeric fields are sanitized at post/trigger
 * time: non-positive or non-finite velocity/pitch fall back to 1, then clamp
 * to [0,2] and [0.03125,32]; non-finite brightness_delta becomes 0 and clamps
 * to [-1,1]; non-positive or non-finite decay_scale falls back to 1 and
 * clamps to [0.05,8]; non-finite gain_scale falls back to 1 and clamps to
 * [0,8]; non-finite positions become 0. */
typedef struct mel_event {
    uint32_t type;       /* MEL_EVENT_PLAY only */
    uint32_t patch_id;   /* registered patch id */
    uint32_t bus;        /* 0..MEL_BUS_COUNT-1; metadata/routing tag */
    uint32_t flags;      /* MEL_EVENT_FLAG_* */
    uint32_t seed;
    uint64_t timestamp_ns; /* 0 immediate; else host monotonic nanoseconds */
    int32_t priority;    /* higher wins stealing; HIGH_PRIORITY adds 10000 */
    float velocity;      /* (0,2], default 1 */
    float pitch;         /* frequency multiplier, default 1 */
    float brightness_delta; /* [-1,1], shifts patch brightness by 0.5x */
    float decay_scale;   /* default 1; >0 */
    float gain_scale;    /* default 1; >=0 */
    float position[3];   /* opaque coordinates copied to split-output info */
} mel_event;

/* Runtime configuration. A NULL config passed to mel_runtime_create() uses
 * the defaults documented below; use mel_runtime_config_default() for the
 * canonical default struct. In a non-NULL config, zero max_voices, seed,
 * sample_rate, and control_smoothing_s select their documented fallbacks,
 * while master_gain is used as provided (zero mutes). */
typedef struct mel_runtime_config {
    uint32_t max_voices;        /* 0 => min(32, MEL_MAX_VOICES); invalid above max */
    uint32_t seed;              /* 0 => 1 */
    uint32_t sample_rate;       /* 0 => 48000; MEL_SAMPLE_RATE_MIN..MAX */
    float master_gain;          /* finite [0,8]; 0 in zeroed struct is mute */
    float control_smoothing_s;  /* 0 => 0.03; must be finite >=0 */
} mel_runtime_config;

/* Runtime counters snapshot. All fields are monotonic except active_voices
 * and pending_events, which report current published state. */
typedef struct mel_runtime_stats {
    uint64_t dropped_events;       /* queue-full event drops */
    uint64_t rendered_frames;      /* non-empty frames rendered */
    uint64_t score_steps;          /* steps emitted by optional score module */
    uint64_t dropped_voices;       /* stealing/missing sample/spatial drops */
    uint32_t active_voices;
    uint32_t pending_events;
    uint32_t dropped_future_events; /* pending-table overflow drops */
} mel_runtime_stats;

/* Compiled-in limits queried with mel_get_limits(). Values always reflect
 * the linked library's build-time configuration. */
typedef struct mel_limits {
    uint32_t abi_version;
    uint32_t max_voices;
    uint32_t max_patches;
    uint32_t max_samples;
    uint32_t max_partials;
    uint32_t max_steps;
    uint32_t max_tracks;
    uint32_t generator_state_size;
    uint32_t event_queue_capacity;
    uint32_t pending_events;
    uint32_t drain_budget;
    uint32_t sample_rate_min;
    uint32_t sample_rate_max;
    uint32_t default_block_frames;
    uint32_t bus_count;
    uint32_t control_count;
} mel_limits;

/* Split-output metadata for one dry spatial source slot. */
typedef struct mel_source_block {
    uint32_t voice_index; /* runtime voice slot */
    uint32_t patch_id;
    uint32_t bus;         /* event bus tag */
    uint32_t flags;       /* event flags */
    float position[3];    /* event position coordinates */
    float gain;           /* source gain (currently 1.0) */
} mel_source_block;

/* Diagnostic snapshot, published atomically at the end of each render block
 * (including zero-frame drains). Safe to query from another thread.
 * block_source is UINT32_MAX when the voice is inactive or was not assigned
 * a split-output source slot. */
typedef struct mel_voice_info {
    uint32_t active;
    uint32_t patch_id;
    uint32_t bus;
    uint32_t flags;
    uint32_t block_source;
    int32_t priority;
    float level;
    float position[3];
} mel_voice_info;

/* Human-readable message for a mel_result code. Never returns NULL. */
MEL_API const char *mel_result_message(int result);

/* Fill limits with the compiled-in capacity and ABI values. NULL is ignored. */
MEL_API void mel_get_limits(mel_limits *limits);

/* Fill config with canonical defaults: max_voices=min(32,MEL_MAX_VOICES),
 * seed=0x4d454c4f, sample_rate=48000, master_gain=1, smoothing=0.03. */
MEL_API void mel_runtime_config_default(mel_runtime_config *config);

/* Initialize patch with id/kind and valid defaults for all fields. For
 * SAMPLE set params.sample.sample_id; for CUSTOM set params.custom.generator.
 * NULL is ignored. */
MEL_API void mel_patch_init(mel_patch *patch, uint32_t id, uint32_t kind);

/* Validate all patch fields and the kind-selected params member. Returns
 * MEL_OK or MEL_ERR_INVALID. NULL is invalid. */
MEL_API int mel_patch_validate(const mel_patch *patch);

/* Initialize a play event for patch_id with type=MEL_EVENT_PLAY, velocity=1,
 * pitch=1, decay_scale=1, gain_scale=1, zero modulation/timestamp. NULL is
 * ignored. */
MEL_API void mel_event_init(mel_event *event, uint32_t patch_id);

/* Initialize a play event with explicit routing, priority, seed and
 * timestamp fields. Numeric values are sanitized when posted/triggered. NULL
 * is ignored. */
MEL_API void mel_event_init_play(mel_event *event, uint32_t patch_id,
                                 float velocity, float pitch, int32_t priority,
                                 uint32_t bus, uint32_t flags, uint32_t seed,
                                 uint64_t timestamp_ns);

/* Set and sanitize modulation fields: non-finite brightness_delta becomes 0;
 * non-positive or non-finite decay_scale falls back to 1; non-finite
 * gain_scale falls back to 1. Finite values then clamp to [-1,1], [0.05,8],
 * and [0,8] respectively. NULL is ignored. */
MEL_API void mel_event_set_modulation(mel_event *event, float brightness_delta,
                                      float decay_scale, float gain_scale);

/* Allocate and initialize a runtime. config==NULL uses defaults. The runtime
 * owns no samples or user pointers but does own optional hook/effects state
 * attached to it. On failure returns NULL and writes a NUL-terminated message
 * to err when err!=NULL and err_cap>0. Errors: "mel: invalid config:
 * sample_rate", "mel: invalid config: max_voices", "mel: invalid config:
 * master_gain", "mel: invalid config: control_smoothing_s", or "mel: out of
 * memory". Owner thread only. */
MEL_API mel_runtime *mel_runtime_create(const mel_runtime_config *config,
                                        char *err, size_t err_cap);

/* Destroy runtime-owned resources and voices. Requires render quiescence.
 * Optional effects objects must be destroyed or detached first. NULL is
 * ignored. */
MEL_API void mel_runtime_destroy(mel_runtime *runtime);

/* Return configured sample rate, or 0 for NULL. */
MEL_API uint32_t mel_runtime_sample_rate(const mel_runtime *runtime);

/* Return configured max voice count, or 0 for NULL. */
MEL_API uint32_t mel_runtime_max_voices(const mel_runtime *runtime);

/* Register or replace a patch by id. Returns MEL_OK, MEL_ERR_INVALID for an
 * invalid patch, or MEL_ERR_FULL when all MEL_MAX_PATCHES slots are in use and
 * id is new. Owner thread only while quiescent. */
MEL_API int mel_runtime_register_patch(mel_runtime *runtime,
                                       const mel_patch *patch);

/* Register or replace caller-owned sample metadata by id. Returns MEL_OK,
 * MEL_ERR_INVALID for malformed metadata, or MEL_ERR_FULL when all
 * MEL_MAX_SAMPLES slots are in use and id is new. Owner thread only while
 * quiescent. */
MEL_API int mel_runtime_register_sample(mel_runtime *runtime,
                                        const mel_sample *sample);

/* Queue a voice event from the single producer thread. Validation rejects
 * bad type/bus/flags/unknown patch with MEL_ERR_INVALID. Queue exhaustion is
 * recoverable: returns MEL_ERR_FULL and increments dropped_events. */
MEL_API int mel_runtime_post_event(mel_runtime *runtime,
                                   const mel_event *event);

/* Construct and post a play event; equivalent to mel_event_init_play() plus
 * mel_runtime_post_event(). */
MEL_API int mel_runtime_play(mel_runtime *runtime, uint32_t patch_id,
                             float velocity, float pitch, int32_t priority,
                             uint32_t bus, uint32_t flags, uint32_t seed,
                             uint64_t timestamp_ns);

/* Set an atomic control target. control==0 is master gain [0,8]; IDs 1..7
 * clamp to [0,1]; other IDs are ignored; non-finite becomes 0. Safe from any
 * thread. The render thread smooths toward targets. */
MEL_API void mel_runtime_set_control(mel_runtime *runtime, uint32_t control,
                                     float value);

/* Return the most recently set control target, or 0 for invalid id/NULL.
 * Safe from any thread. */
MEL_API float mel_runtime_get_control(const mel_runtime *runtime,
                                      uint32_t control);

/* Replace the post-mix callback (fn==NULL clears it and user). Must be set
 * while render is quiescent; not atomic. See mel_post_process_fn contract. */
MEL_API void mel_runtime_set_post_process(mel_runtime *runtime,
                                          mel_post_process_fn fn, void *user);

/* Request pause/resume from any thread. Pause takes effect on the next render
 * block, discards queued events at drain, and freezes score progression while
 * active voices continue to age. */
MEL_API void mel_runtime_set_paused(mel_runtime *runtime, int paused);

/* Return non-zero if pause was requested, else 0. */
MEL_API int mel_runtime_is_paused(const mel_runtime *runtime);

/* Request a reset at the next render call: clears voices/pending events,
 * resets score state, and uses seed (0 => 1). Stale queued events are dropped.
 * Safe from any thread. */
MEL_API void mel_runtime_reset(mel_runtime *runtime, uint32_t seed);

/* Render interleaved stereo frames. frames==0 is a zero-frame event drain:
 * drains up to MEL_DRAIN_BUDGET queued events, publishes diagnostics, and
 * does not advance rendered frames or score time. Returns MEL_OK or
 * MEL_ERR_INVALID for NULL runtime or non-empty NULL out. Allocation-free,
 * lock-free, and I/O-free on the render thread. */
MEL_API int mel_runtime_render(mel_runtime *runtime, float *out,
                               uint32_t frames, uint64_t frame_index,
                               uint64_t anchor_ns);

/* Split render: non-spatial voices (all buses summed) produce stereo_2d with
 * master/post/limit; spatial voices produce sanitized dry mono without master,
 * post, or limiter. dry_mono is slot-major [slot*frames+i]; source_info has
 * max_sources entries and is zeroed. max_sources is clamped to MEL_MAX_VOICES.
 * Returns number of dry sources (>=0), or MEL_ERR_INVALID (NULL runtime, bad
 * non-empty output pointers, or frames>0 with max_sources>0 and missing dry or
 * info buffers). Spatial voices without an available slot are dropped and
 * counted in dropped_voices. */
MEL_API int mel_runtime_render_buses(mel_runtime *runtime, float *stereo_2d,
                                     float *dry_mono, uint32_t max_sources,
                                     mel_source_block *source_info,
                                     uint32_t frames, uint64_t frame_index,
                                     uint64_t anchor_ns);

/* Copy current runtime statistics. Each counter is updated atomically, but
 * values may advance independently while producer/render threads are active.
 * NULL stats ignored. */
MEL_API void mel_runtime_get_stats(const mel_runtime *runtime,
                                   mel_runtime_stats *stats);

/* Read the coherent published diagnostic snapshot for voice_index
 * (0..max_voices-1). Returns MEL_OK, or MEL_ERR_INVALID for NULL/invalid
 * index. Inactive voices return a zeroed info. block_source is UINT32_MAX
 * when a voice is inactive or was not assigned a split-output source slot.
 * Safe from any thread after a render/drain publishes diagnostics. */
MEL_API int mel_runtime_get_voice_info(const mel_runtime *runtime,
                                       uint32_t voice_index,
                                       mel_voice_info *info);

/* Return published atomic voice level for voice_index, or 0 for invalid
 * index/NULL. Safe from any thread. */
MEL_API float mel_runtime_current_voice_level(const mel_runtime *runtime,
                                              uint32_t voice_index);

#ifdef __cplusplus
}
#endif
#endif
