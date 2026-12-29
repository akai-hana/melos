/* SPDX-License-Identifier: MPL-2.0 */
#ifndef MEL_INTERNAL_H
#define MEL_INTERNAL_H

#include "mel.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Internal cross-module helpers must remain linkable when the core and
 * optional modules are built as separate shared libraries. They are not part
 * of the public API or installed headers. */
#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(MEL_CORE_BUILDING_SHARED)
#    define MEL_INTERNAL_API __declspec(dllexport)
#  elif defined(MEL_USING_SHARED)
#    define MEL_INTERNAL_API __declspec(dllimport)
#  else
#    define MEL_INTERNAL_API
#  endif
#elif defined(MEL_CORE_BUILDING_SHARED) && (defined(__GNUC__) || defined(__clang__))
#  define MEL_INTERNAL_API __attribute__((visibility("default")))
#else
#  define MEL_INTERNAL_API
#endif

#define MEL_PATCH_SLOTS MEL_MAX_PATCHES
#define MEL_SAMPLE_SLOTS MEL_MAX_SAMPLES
#define MEL_QUEUE_MASK (MEL_EVENT_QUEUE_CAPACITY - 1u)
#define MEL_DENORMAL_FLOOR 1.0e-30f
#define MEL_PRIORITY_HIGH_BOOST 10000
#define MEL_PI 3.14159265358979323846
#define MEL_TWO_PI ((float)(2.0 * MEL_PI))

_Static_assert(MEL_EVENT_QUEUE_CAPACITY >= 2u &&
               (MEL_EVENT_QUEUE_CAPACITY & (MEL_EVENT_QUEUE_CAPACITY - 1u)) == 0u,
               "MEL_EVENT_QUEUE_CAPACITY must be a power of two");
_Static_assert(MEL_MAX_VOICES > 0u, "MEL_MAX_VOICES must be positive");
_Static_assert(MEL_MAX_PATCHES > 0u, "MEL_MAX_PATCHES must be positive");
_Static_assert(MEL_MAX_SAMPLES > 0u, "MEL_MAX_SAMPLES must be positive");
_Static_assert(MEL_MAX_PARTIALS > 0u, "MEL_MAX_PARTIALS must be positive");
_Static_assert(MEL_MAX_STEPS <= 32u, "MEL_MAX_STEPS cannot exceed 32");
_Static_assert(MEL_PENDING_EVENTS > 0u, "MEL_PENDING_EVENTS must be positive");
_Static_assert(MEL_GENERATOR_STATE_SIZE > 0u,
               "MEL_GENERATOR_STATE_SIZE must be positive");
_Static_assert(MEL_BUS_COUNT > 0u, "MEL_BUS_COUNT must be positive");
_Static_assert(MEL_CONTROL_COUNT > 1u, "MEL_CONTROL_COUNT must include master gain");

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
    int spatial;
    uint32_t patch_id;
    uint32_t kind;
    uint32_t bus;
    uint32_t flags;
    uint32_t seed;
    uint32_t rng;
    uint32_t serial;
    int32_t priority;
    uint32_t partial_count;
    uint32_t sample_id;
    const mel_sample *sample;
    float age_s;
    float duration_s;
    float attack_s;
    float gain;
    float velocity;
    float brightness;
    float decay;
    float stretch;
    float sweep;
    float shimmer;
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

typedef struct mel_render_ctx {
    int split;
    float *dry_mono;
    uint32_t max_sources;
    mel_source_block *source_info;
    uint32_t frames;
    uint32_t next_slot;
} mel_render_ctx;

typedef void (*mel_frame_hook_fn)(void *user, mel_runtime *runtime,
                                  mel_render_ctx *ctx, uint64_t abs_frame,
                                  float dt, int paused);
typedef void (*mel_reset_hook_fn)(void *user, mel_runtime *runtime);
typedef void (*mel_free_hook_fn)(void *user);

typedef struct mel_voice_diag {
    _Atomic uint32_t sequence;
    _Atomic uint32_t active;
    _Atomic uint32_t patch_id;
    _Atomic uint32_t bus;
    _Atomic uint32_t flags;
    _Atomic uint32_t block_source;
    _Atomic int32_t priority;
    _Atomic uint32_t level_bits;
    _Atomic uint32_t position_bits[3];
} mel_voice_diag;

struct mel_runtime {
    uint32_t max_voices;
    uint32_t sample_rate;
    uint32_t seed;
    float master_gain;
    float control_smoothing_s;

    mel_patch patches[MEL_PATCH_SLOTS];
    uint32_t patch_count;
    mel_sample samples[MEL_SAMPLE_SLOTS];
    uint32_t sample_count;

    mel_frame_hook_fn frame_hook;
    mel_reset_hook_fn reset_hook;
    mel_free_hook_fn hook_free;
    void *hook_user;

    mel_post_process_fn post_fn;
    void *post_user;

    mel_voice voices[MEL_MAX_VOICES];
    uint32_t next_serial;
    _Atomic uint32_t active_voice_count;
    mel_voice_diag diag[MEL_MAX_VOICES];

    _Atomic uint32_t event_tail;
    _Atomic uint32_t event_head;
    mel_queued_event queue[MEL_EVENT_QUEUE_CAPACITY];
    mel_pending_event pending[MEL_PENDING_EVENTS];
    uint32_t pending_count;
    _Atomic uint32_t pending_event_count;

    _Atomic uint32_t control_bits[MEL_CONTROL_COUNT];
    float controls[MEL_CONTROL_COUNT];
    float control_target[MEL_CONTROL_COUNT];
    float master_smooth;
    _Atomic uint32_t pause_state;
    _Atomic uint32_t generation;
    _Atomic uint32_t reset_seed;
    uint32_t local_generation;
    uint32_t local_epoch;

    _Atomic uint64_t dropped_events;
    _Atomic uint64_t rendered_frames;
    _Atomic uint64_t score_steps;
    _Atomic uint64_t dropped_voices;
    _Atomic uint32_t dropped_future_events;
};

static inline uint32_t mel_float_bits(float value) {
    union { float f; uint32_t u; } v;
    v.f = value;
    return v.u;
}

static inline float mel_bits_float(uint32_t bits) {
    union { float f; uint32_t u; } v;
    v.u = bits;
    return v.f;
}

static inline float mel_clampf(float value, float lo, float hi) {
    return value < lo ? lo : (value > hi ? hi : value);
}

static inline void mel_set_error(char *err, size_t err_cap,
                                 const char *message) {
    if (err && err_cap) {
        if (message) snprintf(err, err_cap, "%s", message);
        else err[0] = '\0';
    }
}

static inline float mel_sanitize(float value) {
    if (!(value == value)) return 0.0f;
    if (value > 3.402823466e+38f || value < -3.402823466e+38f) return 0.0f;
    if (value > -MEL_DENORMAL_FLOOR && value < MEL_DENORMAL_FLOOR) return 0.0f;
    return value;
}

static inline int mel_isfinite(float value) {
    return !(value != value) && value <= 3.402823466e+38f &&
           value >= -3.402823466e+38f;
}

static inline int mel_in_range(float value, float lo, float hi) {
    return mel_isfinite(value) && value >= lo && value <= hi;
}

static inline int mel_event_flags_valid(uint32_t flags) {
    return (flags & ~(MEL_EVENT_FLAG_HIGH_PRIORITY |
                      MEL_EVENT_FLAG_SPATIAL)) == 0;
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

/* Packed pause/epoch publication: bit 0 is paused, upper bits are epoch. */
static inline uint32_t mel_pause_pack(uint32_t epoch, int paused) {
    return (epoch << 1) | (paused ? 1u : 0u);
}

static inline uint32_t mel_pause_epoch(uint32_t state) {
    return state >> 1;
}

static inline int mel_pause_is_paused(uint32_t state) {
    return (int)(state & 1u);
}

/* Shared internal helpers. */
float mel_sanitize_control_value(uint32_t control, float value);
float mel_event_decay_scale(const mel_event *event);
float mel_event_gain_scale(const mel_event *event);
int mel_internal_validate_event(const mel_event *event);
mel_patch *mel_find_patch(mel_runtime *runtime, uint32_t id);
MEL_INTERNAL_API const mel_patch *mel_find_patch_const(const mel_runtime *runtime, uint32_t id);
const mel_sample *mel_find_sample(const mel_runtime *runtime, uint32_t id);
mel_sample *mel_find_sample_mut(mel_runtime *runtime, uint32_t id);

int mel_internal_post_event(mel_runtime *runtime, const mel_event *event);
void mel_internal_drain_queue(mel_runtime *runtime, uint64_t frame_index,
                              uint64_t anchor_ns, int paused);
void mel_internal_pending_clear(mel_runtime *runtime);
void mel_internal_apply_pending(mel_runtime *runtime, uint64_t abs_frame,
                                mel_render_ctx *ctx);

void mel_internal_clear_voices(mel_runtime *runtime);
uint32_t mel_internal_count_active(const mel_runtime *runtime);
void mel_internal_prepare_spatial_slots(mel_runtime *runtime,
                                        mel_render_ctx *ctx);
int mel_internal_start_voice(mel_runtime *runtime, const mel_patch *patch,
                             const mel_event *event, mel_render_ctx *ctx);
MEL_INTERNAL_API int mel_internal_trigger_event(mel_runtime *runtime,
                                                mel_render_ctx *ctx,
                                                const mel_event *event);
void mel_internal_publish_diagnostics(mel_runtime *runtime);
void mel_internal_init_diagnostics(mel_runtime *runtime);

void mel_voice_sample(mel_voice *voice, const mel_sample *sample,
                      uint32_t sample_rate, float dt, float *out_l,
                      float *out_r);

int mel_internal_render(mel_runtime *runtime, float *stereo_out,
                        float *dry_mono, uint32_t max_sources,
                        mel_source_block *source_info, uint32_t frames,
                        uint64_t frame_index, uint64_t anchor_ns, int split);
MEL_INTERNAL_API void mel_internal_set_render_hook(
    mel_runtime *runtime, mel_frame_hook_fn frame, mel_reset_hook_fn reset,
    mel_free_hook_fn free_fn, void *user);
MEL_INTERNAL_API void mel_internal_note_score_step(mel_runtime *runtime);

#endif
