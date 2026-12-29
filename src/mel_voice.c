/* SPDX-License-Identifier: MPL-2.0 */
/* Deterministic voice pool, priority stealing, spatial split slots, diagnostics. */
#include "mel_internal.h"

#include <limits.h>
#include <math.h>
#include <string.h>

static void note_dropped_voice(mel_runtime *runtime) {
    atomic_fetch_add_explicit(&runtime->dropped_voices, 1,
                              memory_order_relaxed);
}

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

static void publish_active_voice_diag(mel_voice_diag *diag,
                                      const mel_voice *voice) {
    atomic_store_explicit(&diag->active, 1, memory_order_relaxed);
    atomic_store_explicit(&diag->patch_id, voice->patch_id,
                          memory_order_relaxed);
    atomic_store_explicit(&diag->bus, voice->bus, memory_order_relaxed);
    atomic_store_explicit(&diag->flags, voice->flags, memory_order_relaxed);
    atomic_store_explicit(&diag->block_source,
                          voice->block_source >= 0
                              ? (uint32_t)voice->block_source : UINT32_MAX,
                          memory_order_relaxed);
    atomic_store_explicit(&diag->priority, voice->priority,
                          memory_order_relaxed);
    const float level = mel_clampf(
        fabsf(mel_sanitize(voice->last_l)), 0.0f, 1.0e6f);
    atomic_store_explicit(&diag->level_bits, mel_float_bits(level),
                          memory_order_relaxed);
    for (uint32_t p = 0; p < 3; ++p)
        atomic_store_explicit(&diag->position_bits[p],
                              mel_float_bits(voice->position[p]),
                              memory_order_relaxed);
}

static void publish_voice_diag(mel_voice_diag *diag, const mel_voice *voice,
                               int active) {
    const uint32_t sequence = diag_begin_write(diag);
    if (active) publish_active_voice_diag(diag, voice);
    else clear_voice_diag_fields(diag);
    diag_end_write(diag, sequence);
}

static void clear_voice_diag(mel_voice_diag *diag) {
    publish_voice_diag(diag, NULL, 0);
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

void mel_internal_prepare_spatial_slots(mel_runtime *runtime,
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
                    note_dropped_voice(runtime);
                }
            }
        }
    } else {
        for (uint32_t i = 0; i < runtime->max_voices; ++i)
            runtime->voices[i].block_source = -1;
    }
}

static int32_t event_voice_priority(const mel_event *event) {
    int64_t candidate = (int64_t)event->priority;
    if (event->flags & MEL_EVENT_FLAG_HIGH_PRIORITY)
        candidate += MEL_PRIORITY_HIGH_BOOST;
    if (candidate > INT32_MAX) return INT32_MAX;
    if (candidate < INT32_MIN) return INT32_MIN;
    return (int32_t)candidate;
}

static int find_free_voice(const mel_runtime *runtime) {
    for (uint32_t i = 0; i < runtime->max_voices; ++i) {
        if (!runtime->voices[i].active) return (int)i;
    }
    return -1;
}

static int find_victim_voice(const mel_runtime *runtime) {
    int victim = -1;
    for (uint32_t i = 0; i < runtime->max_voices; ++i) {
        const mel_voice *voice = &runtime->voices[i];
        if (!voice->active) continue;
        if (victim < 0 ||
            voice->priority < runtime->voices[victim].priority ||
            (voice->priority == runtime->voices[victim].priority &&
             voice->serial < runtime->voices[victim].serial)) {
            victim = (int)i;
        }
    }
    return victim;
}

static int select_voice_slot(mel_runtime *runtime, int32_t priority) {
    const int free_slot = find_free_voice(runtime);
    if (free_slot >= 0) return free_slot;
    const int victim = find_victim_voice(runtime);
    if (victim < 0 || priority <= runtime->voices[victim].priority) {
        note_dropped_voice(runtime);
        return -1;
    }
    return victim;
}

static void init_voice_fields(mel_runtime *runtime, mel_voice *voice,
                              const mel_patch *patch, const mel_event *event,
                              const mel_sample *sample, int32_t priority) {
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
}

static int place_spatial_voice(mel_runtime *runtime, mel_voice *voice,
                               uint32_t slot, int32_t old_block_source,
                               mel_render_ctx *ctx) {
    if (voice->spatial && ctx && ctx->split) {
        if (old_block_source >= 0 &&
            (uint32_t)old_block_source < ctx->next_slot &&
            (uint32_t)old_block_source < ctx->max_sources &&
            ctx->dry_mono && ctx->source_info && ctx->frames > 0 &&
            ctx->source_info[old_block_source].voice_index == slot) {
            write_spatial_slot(ctx, voice, slot, (uint32_t)old_block_source);
            return 1;
        }
        if (old_block_source >= 0)
            remove_spatial_slot(runtime, ctx, (uint32_t)old_block_source);
        if (!assign_spatial_slot(ctx, voice, slot)) {
            voice->active = 0;
            note_dropped_voice(runtime);
            return 0;
        }
        return 1;
    }
    if (old_block_source >= 0 && ctx && ctx->split)
        remove_spatial_slot(runtime, ctx, (uint32_t)old_block_source);
    voice->block_source = -1;
    return 1;
}

int mel_internal_start_voice(mel_runtime *runtime, const mel_patch *patch,
                             const mel_event *event, mel_render_ctx *ctx) {
    const mel_sample *sample = NULL;
    if (patch->kind == MEL_PATCH_SAMPLE) {
        sample = mel_find_sample(runtime, patch->params.sample.sample_id);
        if (!sample) {
            note_dropped_voice(runtime);
            return 0;
        }
    }

    const int32_t priority = event_voice_priority(event);
    const int slot = select_voice_slot(runtime, priority);
    if (slot < 0) return 0;

    mel_voice *voice = &runtime->voices[slot];
    const int32_t old_block_source = voice->block_source;
    init_voice_fields(runtime, voice, patch, event, sample, priority);
    return place_spatial_voice(runtime, voice, (uint32_t)slot,
                               old_block_source, ctx);
}

void mel_internal_publish_diagnostics(mel_runtime *runtime) {
    uint32_t active_count = 0;
    for (uint32_t i = 0; i < runtime->max_voices; ++i) {
        const int active = runtime->voices[i].active;
        if (active) active_count++;
        publish_voice_diag(&runtime->diag[i], &runtime->voices[i], active);
    }
    atomic_store_explicit(&runtime->active_voice_count, active_count,
                          memory_order_release);
}
