/* SPDX-License-Identifier: MPL-2.0 */
/* Render loop: lifecycle, event timing, controls, voice mix, post-process,
 * and the unconditional final sanitizer/limiter. */
#include "mel_internal.h"

#include <math.h>
#include <string.h>

int mel_internal_prepare_spatial_slots(mel_runtime *runtime,
                                       mel_render_ctx *ctx);

static void reset_state(mel_runtime *runtime, uint32_t seed) {
    mel_internal_clear_voices(runtime);
    mel_internal_pending_clear(runtime);
    runtime->seed = seed ? seed : 1u;
    if (runtime->reset_hook) runtime->reset_hook(runtime->hook_user, runtime);
}

int mel_internal_render(mel_runtime *runtime, float *stereo_out,
                        float *dry_mono, uint32_t max_sources,
                        mel_source_block *source_info, uint32_t frames,
                        uint64_t frame_index, uint64_t anchor_ns, int split) {
    if (!runtime) return MEL_ERR_INVALID;
    if (frames > 0 && !stereo_out) return MEL_ERR_INVALID;
    if (max_sources > MEL_MAX_VOICES) max_sources = MEL_MAX_VOICES;
    if (split && frames > 0 && max_sources > 0 &&
        (!dry_mono || !source_info))
        return MEL_ERR_INVALID;

    if (split && source_info && max_sources > 0)
        memset(source_info, 0,
               (size_t)max_sources * sizeof(*source_info));

    const uint32_t gen = atomic_load_explicit(&runtime->generation,
                                               memory_order_acquire);
    const uint32_t pause_state = atomic_load_explicit(&runtime->pause_state,
                                                      memory_order_acquire);
    const uint32_t epoch = mel_pause_epoch(pause_state);
    const int paused = mel_pause_is_paused(pause_state);
    if (gen != runtime->local_generation) {
        runtime->local_generation = gen;
        runtime->local_epoch = epoch;
        const uint32_t reset_seed = atomic_load_explicit(&runtime->reset_seed,
                                                         memory_order_acquire);
        reset_state(runtime, reset_seed);
    }
    if (epoch != runtime->local_epoch) {
        runtime->local_epoch = epoch;
        mel_internal_pending_clear(runtime);
    }

    for (uint32_t c = 0; c < MEL_CONTROL_COUNT; ++c) {
        runtime->control_target[c] = mel_bits_float(atomic_load_explicit(
            &runtime->control_bits[c], memory_order_acquire));
    }

    mel_render_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.split = split ? 1 : 0;
    ctx.dry_mono = dry_mono;
    ctx.max_sources = max_sources;
    ctx.source_info = source_info;
    ctx.frames = frames;
    ctx.next_slot = 0;
    mel_internal_drain_queue(runtime, frame_index, anchor_ns, frames, paused);
    if (frames == 0) {
        mel_internal_publish_diagnostics(runtime);
        return MEL_OK;
    }
    mel_internal_prepare_spatial_slots(runtime, &ctx);

    const float dt = 1.0f / (float)runtime->sample_rate;
    const float control_coeff = runtime->control_smoothing_s > 0.0f
        ? 1.0f - expf(-dt / runtime->control_smoothing_s) : 1.0f;

    for (uint32_t i = 0; i < frames; ++i) {
        const uint64_t abs_frame = frame_index + (uint64_t)i;
        mel_internal_apply_pending(runtime, abs_frame, &ctx);
        for (uint32_t c = 0; c < MEL_CONTROL_COUNT; ++c) {
            runtime->controls[c] +=
                (runtime->control_target[c] - runtime->controls[c]) *
                control_coeff;
        }
        if (runtime->frame_hook)
            runtime->frame_hook(runtime->hook_user, runtime, &ctx, abs_frame,
                                dt, paused);

        float mix_l = 0.0f;
        float mix_r = 0.0f;
        for (uint32_t vi = 0; vi < runtime->max_voices; ++vi) {
            mel_voice *voice = &runtime->voices[vi];
            if (!voice->active) continue;
            float vl = 0.0f;
            float vr = 0.0f;
            mel_voice_sample(voice, voice->sample, runtime->sample_rate, dt,
                             &vl, &vr);
            if (voice->spatial && ctx.split) {
                if (voice->block_source >= 0) {
                    float *dst = ctx.dry_mono +
                        (size_t)voice->block_source * (size_t)frames;
                    dst[i] = mel_sanitize((vl + vr) * 0.5f);
                }
            } else {
                mix_l += vl;
                mix_r += vr;
            }
            voice->age_s += dt;
            if (voice->age_s >= voice->duration_s) voice->active = 0;
        }
        const float master = runtime->controls[MEL_CONTROL_MASTER_GAIN];
        stereo_out[(size_t)i * 2u] = mel_sanitize(mix_l * master);
        stereo_out[(size_t)i * 2u + 1u] = mel_sanitize(mix_r * master);
    }

    if (runtime->post_fn) {
        runtime->post_fn(runtime->post_user, stereo_out, frames,
                         runtime->sample_rate, frame_index);
    }
    for (size_t i = 0; i < (size_t)frames * 2u; ++i) {
        stereo_out[i] = mel_clampf(mel_sanitize(stereo_out[i]), -1.0f, 1.0f);
    }

    mel_internal_publish_diagnostics(runtime);
    atomic_fetch_add_explicit(&runtime->rendered_frames, frames,
                              memory_order_relaxed);
    return ctx.split ? (int)ctx.next_slot : MEL_OK;
}

int mel_runtime_render(mel_runtime *runtime, float *out, uint32_t frames,
                       uint64_t frame_index, uint64_t anchor_ns) {
    if (frames == 0) out = NULL;
    return mel_internal_render(runtime, out, NULL, 0, NULL, frames, frame_index,
                               anchor_ns, 0) < 0 ? MEL_ERR_INVALID : MEL_OK;
}

int mel_runtime_render_buses(mel_runtime *runtime, float *stereo_2d,
                             float *dry_mono, uint32_t max_sources,
                             mel_source_block *source_info, uint32_t frames,
                             uint64_t frame_index, uint64_t anchor_ns) {
    return mel_internal_render(runtime, stereo_2d, dry_mono, max_sources,
                               source_info, frames, frame_index, anchor_ns, 1);
}
