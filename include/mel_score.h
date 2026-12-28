/* SPDX-License-Identifier: MPL-2.0 */
/* Optional generic step sequencer for Melos. No built-in melody or roles. */
#ifndef MEL_SCORE_H
#define MEL_SCORE_H
#include "mel.h"
#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(MEL_SCORE_BUILDING_SHARED)
#    define MEL_SCORE_API __declspec(dllexport)
#  elif defined(MEL_USING_SHARED)
#    define MEL_SCORE_API __declspec(dllimport)
#  else
#    define MEL_SCORE_API
#  endif
#elif defined(MEL_SCORE_BUILDING_SHARED) && (defined(__GNUC__) || defined(__clang__))
#  define MEL_SCORE_API __attribute__((visibility("default")))
#else
#  define MEL_SCORE_API
#endif
#ifdef __cplusplus
extern "C" {
#endif

/* Called on the render thread after a step's tracks are triggered. Must obey
 * the render-thread allocation/lock/I/O/blocking rules. */
typedef void (*mel_step_callback)(void *user, uint64_t step, uint32_t bar,
                                  uint32_t step_in_bar);

/* One sequencer step. patch_id==0 is a rest; otherwise patch_id must match a
 * registered patch at attach time. Fields use mel_event normalization rules. */
typedef struct mel_score_step {
    uint32_t patch_id; /* 0 = rest */
    uint32_t bus;      /* 0..MEL_BUS_COUNT-1 */
    uint32_t flags;    /* MEL_EVENT_FLAG_* */
    int32_t priority;
    float velocity;
    float pitch;
    float brightness_delta;
    float decay_scale;
    float gain_scale;
} mel_score_step;

/* One caller-defined track. Pattern A is used by default; pattern B replaces
 * it on alternating multi-bar spans when pattern_b_steps>0 and
 * pattern_b_every_bars>0. Patterns are copied at attach time. */
typedef struct mel_score_track {
    mel_score_step pattern_a[MEL_MAX_STEPS];
    uint32_t pattern_a_steps; /* 0 => min(16, MEL_MAX_STEPS); max MEL_MAX_STEPS */
    mel_score_step pattern_b[MEL_MAX_STEPS];
    uint32_t pattern_b_steps; /* 0 disables alternate pattern */
    uint32_t pattern_b_every_bars; /* 0 disables alternation */
} mel_score_track;

/* Score configuration. bpm is finite 20..400; beats_per_bar and
 * steps_per_beat are 1..16; track_count <= MEL_MAX_TRACKS; tracks may be NULL
 * only when track_count==0. A callback-only score is valid. */
typedef struct mel_score_config {
    float bpm;              /* 20..400 */
    uint32_t beats_per_bar; /* 1..16 */
    uint32_t steps_per_beat; /* 1..16 */
    const mel_score_track *tracks;
    uint32_t track_count;   /* <= MEL_MAX_TRACKS */
    mel_step_callback step_callback;
    void *step_user;
} mel_score_config;

/* Fill config with defaults: bpm=120, beats_per_bar=4, steps_per_beat=4,
 * tracks=NULL, track_count=0, callbacks NULL. NULL is ignored. */
MEL_SCORE_API void mel_score_config_default(mel_score_config *config);

/* Attach or replace the score hook. runtime==NULL is invalid. config==NULL
 * detaches the score. Validation is all-or-nothing: an invalid config returns
 * MEL_ERR_INVALID and leaves the previous score unchanged; allocation failure
 * returns MEL_ERR_FULL and leaves the previous score unchanged. On success the
 * config and tracks are copied. Owner thread only, while render is quiescent. */
MEL_SCORE_API int mel_score_attach(mel_runtime *runtime,
                             const mel_score_config *config);

/* Detach the active score, if any. NULL is ignored. Do this before runtime
 * destruction only if you need to replace it; runtime destruction frees it. */
MEL_SCORE_API void mel_score_detach(mel_runtime *runtime);

#ifdef __cplusplus
}
#endif
#endif
