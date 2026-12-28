/* SPDX-License-Identifier: MPL-2.0 */
/* Deterministic voice pool, priority stealing, spatial split slots, diagnostics. */
#include "mel_internal.h"

#include <limits.h>
#include <math.h>
#include <string.h>

static uint32_t diag_begin_write(mel_voice_diag *diag) {
    const uint32_t sequence = atomic_load_explicit(&diag->sequence,
                                                    memory_order_relaxed);
    atomic_store_explicit(&diag->sequence, sequence + 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    return sequence;
}

static void diag_end_write(mel_voice_diag *diag, uint32_t sequence) {
    atomic_store_explicit(&diag->sequence, sequence + 2u,
                          memory_order_release);
}

static void clear_voice_diag_fields(mel_voice_diag *diag) {
    atomic_store_explicit(&diag->active, 0, memory_order_relaxed);
    atomic_store_explicit(&diag->patch_id, 0, memory_order_relaxed);
    atomic_store_explicit(&diag->bus, 0, memory_order_relaxed);
    atomic_store_explicit(&diag->flags, 0, memory_order_relaxed);
    atomic_store_explicit(&diag->block_source, UINT32_MAX, memory_order_relaxed);
    atomic_store_explicit(&diag->priority, 0, memory_order_relaxed);
    atomic_store_explicit(&diag->level_bits, 0, memory_order_relaxed);
    for (uint32_t i = 0; i < 3; ++i)
        atomic_store_explicit(&diag->position_bits[i], 0, memory_order_relaxed);
}

static void clear_voice_diag(mel_voice_diag *diag) {
    const uint32_t sequence = diag_begin_write(diag);
    clear_voice_diag_fields(diag);
    diag_end_write(diag, sequence);
}

void mel_internal_init_diagnostics(mel_runtime *runtime) {
    for (uint32_t i = 0; i < MEL_MAX_VOICES; ++i) {
        atomic_init(&runtime->diag[i].sequence, 0u);
        clear_voice_diag_fields(&runtime->diag[i]);
    }
}

void mel_internal_clear_voices(mel_runtime *runtime) {
    for (uint32_t i = 0; i < MEL_MAX_VOICES; ++i) {
        runtime->voices[i].active = 0;
        runtime->voices[i].block_source = -1;
        runtime->voices[i].last_l = 0.0f;
        clear_voice_diag(&runtime->diag[i]);
    }
    atomic_store_explicit(&runtime->active_voice_count, 0,
                          memory_order_release);
}

uint32_t mel_internal_count_active(const mel_runtime *runtime) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < runtime->max_voices; ++i)
        if (runtime->voices[i].active) ++count;
    return count;
}

static void write_spatial_slot(mel_render_ctx *ctx, mel_voice *voice,
                               uint32_t voice_index, uint32_t slot) {
    float *dst = ctx->dry_mono + (size_t)slot * (size_t)ctx->frames;
    memset(dst, 0, (size_t)ctx->frames * sizeof(float));
    mel_source_block *info = &ctx->source_info[slot];
    memset(info, 0, sizeof(*info));
    info->voice_index = voice_index;
    info->patch_id = voice->patch_id;
    info->bus = voice->bus;
    info->flags = voice->flags;
    info->position[0] = voice->position[0];
    info->position[1] = voice->position[1];
    info->position[2] = voice->position[2];
    info->gain = 1.0f;
    voice->block_source = (int32_t)slot;
}

static int assign_spatial_slot(mel_render_ctx *ctx, mel_voice *voice,
                               uint32_t voice_index) {
    if (!ctx || !ctx->split || !ctx->dry_mono || !ctx->source_info ||
        ctx->next_slot >= ctx->max_sources || ctx->frames == 0) {
        voice->block_source = -1;
        return 0;
    }
    const uint32_t slot = ctx->next_slot++;
    write_spatial_slot(ctx, voice, voice_index, slot);
    return 1;
}

static void remove_spatial_slot(mel_runtime *runtime, mel_render_ctx *ctx,
                                uint32_t slot) {
    if (!ctx || !ctx->split || !ctx->dry_mono || !ctx->source_info ||
        ctx->frames == 0 || slot >= ctx->next_slot)
        return;
    const uint32_t last = ctx->next_slot - 1u;
    if (slot != last) {
        const size_t frame_count = (size_t)ctx->frames;
        memcpy(ctx->dry_mono + (size_t)slot * frame_count,
               ctx->dry_mono + (size_t)last * frame_count,
               frame_count * sizeof(float));
        ctx->source_info[slot] = ctx->source_info[last];
        const uint32_t owner = ctx->source_info[slot].voice_index;
        if (owner < runtime->max_voices)
            runtime->voices[owner].block_source = (int32_t)slot;
        memset(&ctx->source_info[last], 0, sizeof(ctx->source_info[last]));
        memset(ctx->dry_mono + (size_t)last * frame_count, 0,
               frame_count * sizeof(float));
    } else {
        memset(&ctx->source_info[slot], 0, sizeof(ctx->source_info[slot]));
        memset(ctx->dry_mono + (size_t)slot * (size_t)ctx->frames, 0,
               (size_t)ctx->frames * sizeof(float));
    }
    ctx->next_slot--;
}

int mel_internal_prepare_spatial_slots(mel_runtime *runtime,
                                       mel_render_ctx *ctx) {
    if (ctx->split) {
        if (ctx->source_info && ctx->max_sources > 0 && ctx->frames > 0)
            memset(ctx->source_info, 0,
                   (size_t)ctx->max_sources * sizeof(*ctx->source_info));
        for (uint32_t i = 0; i < runtime->max_voices; ++i) {
            mel_voice *voice = &runtime->voices[i];
            voice->block_source = -1;
            if (voice->active && voice->spatial) {
                if (!assign_spatial_slot(ctx, voice, i)) {
                    voice->active = 0;
                    atomic_fetch_add_explicit(&runtime->dropped_voices, 1,
                                              memory_order_relaxed);
                }
            }
        }
    } else {
        for (uint32_t i = 0; i < runtime->max_voices; ++i)
            runtime->voices[i].block_source = -1;
    }
    return 0;
}

int mel_internal_start_voice(mel_runtime *runtime, const mel_patch *patch,
                             const mel_event *event, mel_render_ctx *ctx) {
    const mel_sample *sample = NULL;
    if (patch->kind == MEL_PATCH_SAMPLE) {
        sample = mel_find_sample(runtime, patch->params.sample.sample_id);
        if (!sample) {
            atomic_fetch_add_explicit(&runtime->dropped_voices, 1,
                                      memory_order_relaxed);
            return 0;
        }
    }

    int64_t candidate_priority = (int64_t)event->priority;
    if (event->flags & MEL_EVENT_FLAG_HIGH_PRIORITY)
        candidate_priority += MEL_PRIORITY_HIGH_BOOST;
    if (candidate_priority > INT32_MAX) candidate_priority = INT32_MAX;
    if (candidate_priority < INT32_MIN) candidate_priority = INT32_MIN;
    const int32_t priority = (int32_t)candidate_priority;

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
            const mel_voice *v = &runtime->voices[i];
            if (!v->active) continue;
            if (victim < 0 ||
                v->priority < runtime->voices[victim].priority ||
                (v->priority == runtime->voices[victim].priority &&
                 v->serial < runtime->voices[victim].serial)) {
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
    const int32_t old_block_source = voice->block_source;
    memset(voice, 0, sizeof(*voice));
    voice->active = 1;
    voice->spatial = ((event->flags & MEL_EVENT_FLAG_SPATIAL) != 0) ||
                     ((patch->flags & MEL_PATCH_FLAG_SPATIAL) != 0);
    voice->patch_id = patch->id;
    voice->kind = patch->kind;
    voice->bus = event->bus;
    voice->flags = event->flags;
    voice->serial = ++runtime->next_serial;
    voice->priority = priority;
    const uint32_t event_seed = event->seed ? event->seed
        : mel_hash_u32(runtime->seed ^ (voice->serial * 2654435761u));
    voice->seed = mel_hash_u32(event_seed ^ patch->seed);
    voice->rng = voice->seed ? voice->seed : 1u;
    voice->duration_s = patch->duration_s;
    voice->attack_s = patch->attack_s;
    voice->gain = patch->gain;
    voice->velocity = event->velocity;
    voice->brightness = mel_clampf(
        patch->brightness + event->brightness_delta * 0.5f, 0.0f, 1.0f);
    voice->decay = patch->decay * mel_event_decay_scale(event);
    voice->gain *= mel_event_gain_scale(event);
    voice->base_freq = patch->base_freq;
    voice->pitch = event->pitch;
    voice->block_source = -1;
    switch (patch->kind) {
        case MEL_PATCH_MODAL:
            voice->partial_count = patch->params.modal.partial_count;
            voice->stretch = patch->params.modal.stretch;
            break;
        case MEL_PATCH_TRANSIENT:
            voice->sweep = patch->params.transient.sweep;
            voice->shimmer = patch->params.transient.shimmer;
            break;
        case MEL_PATCH_FM:
            voice->ratio = patch->params.fm.ratio;
            voice->index = patch->params.fm.index;
            break;
        case MEL_PATCH_SAMPLE:
            voice->sample_id = patch->params.sample.sample_id;
            voice->sample = sample;
            break;
        case MEL_PATCH_CUSTOM:
            voice->generator = patch->params.custom.generator;
            voice->generator_user = patch->params.custom.user;
            for (uint32_t i = 0; i < MEL_GENERATOR_STATE_SIZE; ++i)
                voice->generator_state[i] = patch->params.custom.state[i];
            break;
        default:
            break;
    }
    for (uint32_t i = 0; i < 3; ++i) voice->position[i] = event->position[i];
    if (voice->spatial && ctx && ctx->split) {
        if (old_block_source >= 0 &&
            (uint32_t)old_block_source < ctx->next_slot &&
            (uint32_t)old_block_source < ctx->max_sources &&
            ctx->dry_mono && ctx->source_info && ctx->frames > 0 &&
            ctx->source_info[old_block_source].voice_index == (uint32_t)slot) {
            write_spatial_slot(ctx, voice, (uint32_t)slot,
                               (uint32_t)old_block_source);
        } else {
            if (old_block_source >= 0)
                remove_spatial_slot(runtime, ctx,
                                    (uint32_t)old_block_source);
            if (!assign_spatial_slot(ctx, voice, (uint32_t)slot)) {
                voice->active = 0;
                atomic_fetch_add_explicit(&runtime->dropped_voices, 1,
                                          memory_order_relaxed);
                return 0;
            }
        }
    } else {
        if (old_block_source >= 0 && ctx && ctx->split)
            remove_spatial_slot(runtime, ctx, (uint32_t)old_block_source);
        voice->block_source = -1;
    }
    return 1;
}

void mel_internal_publish_diagnostics(mel_runtime *runtime) {
    uint32_t active_count = 0;
    for (uint32_t i = 0; i < MEL_MAX_VOICES; ++i) {
        mel_voice_diag *diag = &runtime->diag[i];
        if (i < runtime->max_voices && runtime->voices[i].active) {
            const mel_voice *v = &runtime->voices[i];
            active_count++;
            const uint32_t sequence = diag_begin_write(diag);
            atomic_store_explicit(&diag->active, 1, memory_order_relaxed);
            atomic_store_explicit(&diag->patch_id, v->patch_id,
                                  memory_order_relaxed);
            atomic_store_explicit(&diag->bus, v->bus, memory_order_relaxed);
            atomic_store_explicit(&diag->flags, v->flags, memory_order_relaxed);
            atomic_store_explicit(&diag->block_source,
                                  v->block_source >= 0 ? (uint32_t)v->block_source
                                                       : UINT32_MAX,
                                  memory_order_relaxed);
            atomic_store_explicit(&diag->priority, v->priority,
                                  memory_order_relaxed);
            const float level = mel_clampf(
                fabsf(mel_sanitize(v->last_l)), 0.0f, 1.0e6f);
            atomic_store_explicit(&diag->level_bits, mel_float_bits(level),
                                  memory_order_relaxed);
            for (uint32_t p = 0; p < 3; ++p)
                atomic_store_explicit(&diag->position_bits[p],
                                      mel_float_bits(v->position[p]),
                                      memory_order_relaxed);
            diag_end_write(diag, sequence);
        } else {
            clear_voice_diag(diag);
        }
    }
    atomic_store_explicit(&runtime->active_voice_count, active_count,
                          memory_order_release);
}
