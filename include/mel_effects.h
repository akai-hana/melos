/* SPDX-License-Identifier: MPL-2.0 */
/* Optional effects chain for Melos. Disabled stages are bypassed. */
#ifndef MEL_EFFECTS_H
#define MEL_EFFECTS_H
#include "mel.h"
#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(MEL_EFFECTS_BUILDING_SHARED)
#    define MEL_EFFECTS_API __declspec(dllexport)
#  elif defined(MEL_USING_SHARED)
#    define MEL_EFFECTS_API __declspec(dllimport)
#  else
#    define MEL_EFFECTS_API
#  endif
#elif defined(MEL_EFFECTS_BUILDING_SHARED) && (defined(__GNUC__) || defined(__clang__))
#  define MEL_EFFECTS_API __attribute__((visibility("default")))
#else
#  define MEL_EFFECTS_API
#endif
#ifdef __cplusplus
extern "C" {
#endif

/* Neutral post-mix stage configuration. Defaults are fully bypassed:
 * delay_time_s=0.18, delay_feedback=0.25, delay_mix=0, chorus_depth_s=0,
 * chorus_mix=0, drive=1, compressor_threshold=0, compressor_ratio=4,
 * duck_depth=0, duck_release_s=0.16. configure() sanitizes non-finite values
 * and clamps ranges. Delay is bypassed when delay_time_s<=0 or delay_mix<=0;
 * chorus when chorus_depth_s<=0 or chorus_mix<=0; drive when <=1; compressor
 * when ratio<=1 or threshold<=0; duck when duck_depth<=0. Processing order is
 * chorus, delay, duck, drive, compressor, then sanitization. The core limiter
 * remains authoritative after this module. */
typedef struct mel_effects_config {
    float delay_time_s;          /* [0,1] s, 0 bypasses */
    float delay_feedback;        /* [0,0.95] */
    float delay_mix;             /* [0,1], 0 bypasses */
    float chorus_depth_s;        /* [0,0.02] s, 0 bypasses */
    float chorus_mix;            /* [0,1], 0 bypasses */
    float drive;                 /* [1,8], 1 bypasses */
    float compressor_threshold;  /* [0,4], >0 enables */
    float compressor_ratio;      /* [1,20], 1 bypasses */
    float duck_depth;            /* [0,1], 0 disables ducking */
    float duck_release_s;        /* [0.005,5] s */
} mel_effects_config;
typedef struct mel_effects mel_effects;

/* Fill config with the neutral bypass defaults; NULL is ignored. */
MEL_EFFECTS_API void mel_effects_config_default(mel_effects_config *config);

/* Allocate an effects chain for sample_rate (MEL_SAMPLE_RATE_MIN..MAX) and
 * preallocate its delay and chorus buffers. On failure returns NULL and writes
 * "mel: invalid config: sample_rate" or "mel: out of memory" to err when
 * provided. Owner thread only. */
MEL_EFFECTS_API mel_effects *mel_effects_create(uint32_t sample_rate, char *err,
                                        size_t err_cap);

/* Detach if needed and free the effects chain. Effects must be destroyed
 * before the runtime they are attached to, or be detached first. NULL is
 * ignored. */
MEL_EFFECTS_API void mel_effects_destroy(mel_effects *effects);

/* Replace the active configuration, sanitize/clamp its values, reset all
 * internal buffers and envelopes, and reset duck requests. Returns MEL_OK, or
 * MEL_ERR_INVALID for NULL arguments. Owner thread only while quiescent. */
MEL_EFFECTS_API int mel_effects_configure(mel_effects *effects,
                                  const mel_effects_config *config);

/* Attach as the runtime's post-process callback. Requires matching sample
 * rate, returns MEL_ERR_INVALID otherwise. Replaces any existing post-process
 * callback on the runtime. Owner thread only while render is quiescent. */
MEL_EFFECTS_API int mel_effects_attach(mel_effects *effects, mel_runtime *runtime);

/* Remove this module's callback if it is still installed. Does not clear a
 * callback that has since been replaced. Idempotent; NULL is ignored. */
MEL_EFFECTS_API void mel_effects_detach(mel_effects *effects);

/* Producer-safe atomic duck request. depth clamps to [0,1]; seconds==0 uses
 * the configured release, otherwise clamps to (0,5]. Non-finite values become
 * 0. The render thread applies the request on its next block. NULL ignored. */
MEL_EFFECTS_API void mel_effects_duck(mel_effects *effects, float depth, float seconds);

#ifdef __cplusplus
}
#endif
#endif
