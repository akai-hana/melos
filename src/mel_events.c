/* SPDX-License-Identifier: MPL-2.0 */
/* SPSC event intake, timestamp scheduling, pending queue, and delivery. */
#include "mel_internal.h"

#include <string.h>

static int normalize_event(const mel_runtime *runtime, const mel_event *input,
                           mel_event *out) {
    if (!runtime || !input || !out) return MEL_ERR_INVALID;
    if (mel_internal_validate_event(input) != MEL_OK) return MEL_ERR_INVALID;
    if (!mel_find_patch_const(runtime, input->patch_id)) return MEL_ERR_INVALID;
    *out = *input;
    if (!mel_isfinite(out->velocity) || out->velocity <= 0.0f)
        out->velocity = 1.0f;
    out->velocity = mel_clampf(out->velocity, 0.0f, 2.0f);
    if (!mel_isfinite(out->pitch) || out->pitch <= 0.0f) out->pitch = 1.0f;
    out->pitch = mel_clampf(out->pitch, 0.03125f, 32.0f);
    if (!mel_isfinite(out->brightness_delta)) out->brightness_delta = 0.0f;
    out->brightness_delta = mel_clampf(out->brightness_delta, -1.0f, 1.0f);
    out->decay_scale = mel_event_decay_scale(out);
    out->gain_scale = mel_event_gain_scale(out);
    for (uint32_t i = 0; i < 3; ++i) {
        if (!mel_isfinite(out->position[i])) out->position[i] = 0.0f;
    }
    return MEL_OK;
}

int mel_internal_post_event(mel_runtime *runtime, const mel_event *event) {
    mel_event clean;
    if (normalize_event(runtime, event, &clean) != MEL_OK)
        return MEL_ERR_INVALID;
    mel_queued_event queued;
    memset(&queued, 0, sizeof(queued));
    queued.event = clean;
    queued.generation = atomic_load_explicit(&runtime->generation,
                                             memory_order_acquire);
    const uint32_t pause_state = atomic_load_explicit(&runtime->pause_state,
                                                      memory_order_acquire);
    queued.epoch = mel_pause_epoch(pause_state);
    const uint32_t tail = atomic_load_explicit(&runtime->event_tail,
                                               memory_order_relaxed);
    const uint32_t head = atomic_load_explicit(&runtime->event_head,
                                               memory_order_acquire);
    if (tail - head >= MEL_EVENT_QUEUE_CAPACITY) {
        atomic_fetch_add_explicit(&runtime->dropped_events, 1,
                                  memory_order_relaxed);
        return MEL_ERR_FULL;
    }
    runtime->queue[tail & MEL_QUEUE_MASK] = queued;
    atomic_store_explicit(&runtime->event_tail, tail + 1u,
                          memory_order_release);
    return MEL_OK;
}

static void adjust_pending_count(mel_runtime *runtime) {
    atomic_store_explicit(&runtime->pending_event_count, runtime->pending_count,
                          memory_order_release);
}

void mel_internal_pending_clear(mel_runtime *runtime) {
    runtime->pending_count = 0;
    adjust_pending_count(runtime);
}

static void pending_insert(mel_runtime *runtime, const mel_event *event,
                           uint64_t target_frame) {
    if (runtime->pending_count >= MEL_PENDING_EVENTS) {
        atomic_fetch_add_explicit(&runtime->dropped_future_events, 1,
                                  memory_order_relaxed);
        return;
    }
    uint32_t pos = runtime->pending_count;
    while (pos > 0 && runtime->pending[pos - 1].target_frame > target_frame) {
        runtime->pending[pos] = runtime->pending[pos - 1];
        --pos;
    }
    runtime->pending[pos].event = *event;
    runtime->pending[pos].target_frame = target_frame;
    runtime->pending_count++;
    adjust_pending_count(runtime);
}

static void pending_pop(mel_runtime *runtime) {
    if (runtime->pending_count == 0) return;
    for (uint32_t i = 1; i < runtime->pending_count; ++i)
        runtime->pending[i - 1] = runtime->pending[i];
    runtime->pending_count--;
    adjust_pending_count(runtime);
}

void mel_internal_drain_queue(mel_runtime *runtime, uint64_t frame_index,
                              uint64_t anchor_ns, uint32_t frames, int paused) {
    (void)frames;
    uint32_t drained = 0;
    while (drained < MEL_DRAIN_BUDGET) {
        const uint32_t tail = atomic_load_explicit(&runtime->event_tail,
                                                   memory_order_acquire);
        const uint32_t head = atomic_load_explicit(&runtime->event_head,
                                                   memory_order_relaxed);
        if (head == tail) break;
        const mel_queued_event queued = runtime->queue[head & MEL_QUEUE_MASK];
        atomic_store_explicit(&runtime->event_head, head + 1u,
                              memory_order_release);
        drained++;
        if (paused) continue;
        if (queued.generation != runtime->local_generation ||
            queued.epoch != runtime->local_epoch)
            continue;
        uint64_t target = frame_index;
        if (queued.event.timestamp_ns != 0 && anchor_ns != 0 &&
            queued.event.timestamp_ns > anchor_ns) {
            const uint64_t delta = queued.event.timestamp_ns - anchor_ns;
            const double offset_d =
                ((double)delta * (double)runtime->sample_rate) / 1.0e9;
            uint64_t offset = offset_d > 1.0e12
                ? (uint64_t)1.0e12 : (uint64_t)(offset_d + 0.5);
            target = UINT64_MAX - frame_index < offset
                ? UINT64_MAX : frame_index + offset;
        }
        pending_insert(runtime, &queued.event, target);
    }
    adjust_pending_count(runtime);
}

void mel_internal_apply_pending(mel_runtime *runtime, uint64_t abs_frame,
                                mel_render_ctx *ctx) {
    while (runtime->pending_count > 0 &&
           runtime->pending[0].target_frame <= abs_frame) {
        const mel_event event = runtime->pending[0].event;
        pending_pop(runtime);
        mel_internal_trigger_event(runtime, ctx, &event);
    }
}

MEL_INTERNAL_API int mel_internal_trigger_event(mel_runtime *runtime,
                                                mel_render_ctx *ctx,
                                                const mel_event *event) {
    mel_event clean;
    if (normalize_event(runtime, event, &clean) != MEL_OK) return MEL_ERR_INVALID;
    mel_patch *patch = mel_find_patch(runtime, clean.patch_id);
    if (!patch) return MEL_ERR_INVALID;
    return mel_internal_start_voice(runtime, patch, &clean, ctx)
        ? MEL_OK : MEL_ERR_FULL;
}

/* Public producer entry points live here so event validation has one owner. */
int mel_runtime_post_event(mel_runtime *runtime, const mel_event *event) {
    return mel_internal_post_event(runtime, event);
}

int mel_runtime_play(mel_runtime *runtime, uint32_t patch_id, float velocity,
                     float pitch, int32_t priority, uint32_t bus,
                     uint32_t flags, uint32_t seed, uint64_t timestamp_ns) {
    if (!runtime) return MEL_ERR_INVALID;
    mel_event event;
    mel_event_init_play(&event, patch_id, velocity, pitch, priority, bus, flags,
                        seed, timestamp_ns);
    return mel_internal_post_event(runtime, &event);
}
