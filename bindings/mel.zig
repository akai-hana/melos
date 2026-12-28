// SPDX-License-Identifier: MPL-2.0
//! Thin Zig binding for the Melos core.
//!
//! The C core is compiled into this module by `build.zig`; consumers only need
//! to import `melos` and link libc. Optional score/effects bindings live in
//! `melos_score`/`melos_effects`. Adapters are separate optional targets.

const std = @import("std");

pub const c = @import("mel_c");

pub const Runtime = c.mel_runtime;
pub const Patch = c.mel_patch;
pub const PatchParams = c.mel_patch_params;
pub const ModalParams = c.mel_modal_params;
pub const TransientParams = c.mel_transient_params;
pub const FmParams = c.mel_fm_params;
pub const SampleParams = c.mel_sample_params;
pub const CustomParams = c.mel_custom_params;
pub const Sample = c.mel_sample;
pub const Event = c.mel_event;
pub const RuntimeConfig = c.mel_runtime_config;
pub const RuntimeStats = c.mel_runtime_stats;
pub const Limits = c.mel_limits;
pub const SourceBlock = c.mel_source_block;
pub const VoiceInfo = c.mel_voice_info;
pub const Result = c.mel_result;
pub const PatchKind = c.mel_patch_kind;
pub const ControlId = c.mel_control_id;
pub const EventType = c.mel_event_type;
pub const GeneratorFn = c.mel_generator_fn;
pub const PostProcessFn = c.mel_post_process_fn;

pub const max_voices: u32 = c.MEL_MAX_VOICES;
pub const max_patches: u32 = c.MEL_MAX_PATCHES;
pub const max_samples: u32 = c.MEL_MAX_SAMPLES;
pub const max_partials: u32 = c.MEL_MAX_PARTIALS;
pub const max_steps: u32 = c.MEL_MAX_STEPS;
pub const max_tracks: u32 = c.MEL_MAX_TRACKS;
pub const generator_state_size: u32 = c.MEL_GENERATOR_STATE_SIZE;
pub const event_queue_capacity: u32 = c.MEL_EVENT_QUEUE_CAPACITY;
pub const pending_events: u32 = c.MEL_PENDING_EVENTS;
pub const drain_budget: u32 = c.MEL_DRAIN_BUDGET;
pub const sample_rate_min: u32 = c.MEL_SAMPLE_RATE_MIN;
pub const sample_rate_max: u32 = c.MEL_SAMPLE_RATE_MAX;
pub const default_block_frames: u32 = c.MEL_DEFAULT_BLOCK_FRAMES;
pub const bus_count: u32 = c.MEL_BUS_COUNT;
pub const control_slots: u32 = c.MEL_CONTROL_SLOTS;
pub const default_max_voices: u32 = c.MEL_DEFAULT_MAX_VOICES;
pub const default_sample_rate: u32 = c.MEL_DEFAULT_SAMPLE_RATE;
pub const default_control_smoothing_s: f32 = c.MEL_DEFAULT_CONTROL_SMOOTHING_S;

pub const patch_modal: u32 = c.MEL_PATCH_MODAL;
pub const patch_transient: u32 = c.MEL_PATCH_TRANSIENT;
pub const patch_fm: u32 = c.MEL_PATCH_FM;
pub const patch_tone: u32 = c.MEL_PATCH_TONE;
pub const patch_noise: u32 = c.MEL_PATCH_NOISE;
pub const patch_sample: u32 = c.MEL_PATCH_SAMPLE;
pub const patch_custom: u32 = c.MEL_PATCH_CUSTOM;

pub const control_master_gain: u32 = c.MEL_CONTROL_MASTER_GAIN;
pub const control_count: u32 = c.MEL_CONTROL_COUNT;

pub const event_play: u32 = c.MEL_EVENT_PLAY;

pub const event_flag_high_priority: u32 = c.MEL_EVENT_FLAG_HIGH_PRIORITY;
pub const event_flag_spatial: u32 = c.MEL_EVENT_FLAG_SPATIAL;
pub const patch_flag_spatial: u32 = c.MEL_PATCH_FLAG_SPATIAL;

pub const ok: c_int = c.MEL_OK;
pub const err_invalid: c_int = c.MEL_ERR_INVALID;
pub const err_full: c_int = c.MEL_ERR_FULL;
pub const err_unsupported: c_int = c.MEL_ERR_UNSUPPORTED;

pub const version_major: u32 = c.MEL_VERSION_MAJOR;
pub const version_minor: u32 = c.MEL_VERSION_MINOR;
pub const version_patch: u32 = c.MEL_VERSION_PATCH;
pub const version_string: []const u8 = c.MEL_VERSION_STRING;
pub const abi_version: u32 = c.MEL_ABI_VERSION;

pub fn getLimits() Limits {
    var limits: Limits = undefined;
    c.mel_get_limits(&limits);
    return limits;
}

pub fn resultMessage(result: c_int) []const u8 {
    return std.mem.span(c.mel_result_message(result));
}

pub fn defaultConfig() RuntimeConfig {
    var config: RuntimeConfig = undefined;
    c.mel_runtime_config_default(&config);
    return config;
}

pub fn initPatch(id: u32, kind: u32) Patch {
    var patch: Patch = undefined;
    c.mel_patch_init(&patch, id, kind);
    return patch;
}

pub fn validatePatch(patch: *const Patch) c_int {
    return c.mel_patch_validate(patch);
}

pub fn defaultEvent(patch_id: u32) Event {
    var event: Event = undefined;
    c.mel_event_init(&event, patch_id);
    return event;
}

pub fn initEventPlay(
    patch_id: u32,
    velocity: f32,
    pitch: f32,
    priority: i32,
    bus: u32,
    flags: u32,
    seed: u32,
    timestamp_ns: u64,
) Event {
    var event: Event = undefined;
    c.mel_event_init_play(
        &event,
        patch_id,
        velocity,
        pitch,
        priority,
        bus,
        flags,
        seed,
        timestamp_ns,
    );
    return event;
}

pub fn setEventModulation(
    event: *Event,
    brightness_delta: f32,
    decay_scale: f32,
    gain_scale: f32,
) void {
    c.mel_event_set_modulation(event, brightness_delta, decay_scale, gain_scale);
}

/// Create a runtime. `err` may be omitted; on failure an error message is
/// written into it when supplied. Returns null on invalid config or OOM.
pub fn create(config: ?*const RuntimeConfig, err: ?[]u8) ?*Runtime {
    const raw: [*c]const RuntimeConfig = if (config) |ptr| ptr else null;
    var ptr: [*c]u8 = null;
    var cap: usize = 0;
    if (err) |slice| {
        if (slice.len > 0) {
            ptr = slice.ptr;
            cap = slice.len;
        }
    }
    const runtime = c.mel_runtime_create(raw, ptr, cap);
    if (runtime == null) return null;
    return @ptrCast(runtime);
}

pub fn destroy(runtime: ?*Runtime) void {
    c.mel_runtime_destroy(runtime);
}

pub fn sampleRate(runtime: *const Runtime) u32 {
    return c.mel_runtime_sample_rate(runtime);
}

pub fn maxVoices(runtime: *const Runtime) u32 {
    return c.mel_runtime_max_voices(runtime);
}

pub fn registerPatch(runtime: *Runtime, patch: *const Patch) c_int {
    return c.mel_runtime_register_patch(runtime, patch);
}

pub fn registerSample(runtime: *Runtime, sample: *const Sample) c_int {
    return c.mel_runtime_register_sample(runtime, sample);
}

pub fn postEvent(runtime: *Runtime, event: *const Event) c_int {
    return c.mel_runtime_post_event(runtime, event);
}

pub fn play(
    runtime: *Runtime,
    patch_id: u32,
    velocity: f32,
    pitch: f32,
    priority: i32,
    bus: u32,
    flags: u32,
    seed: u32,
    timestamp_ns: u64,
) c_int {
    return c.mel_runtime_play(
        runtime,
        patch_id,
        velocity,
        pitch,
        priority,
        bus,
        flags,
        seed,
        timestamp_ns,
    );
}

pub fn setControl(runtime: *Runtime, control: u32, value: f32) void {
    c.mel_runtime_set_control(runtime, control, value);
}

pub fn getControl(runtime: *const Runtime, control: u32) f32 {
    return c.mel_runtime_get_control(runtime, control);
}

pub fn setPostProcess(runtime: *Runtime, callback: ?c.mel_post_process_fn, user: ?*anyopaque) void {
    c.mel_runtime_set_post_process(runtime, callback, user);
}

pub fn setPaused(runtime: *Runtime, paused: bool) void {
    c.mel_runtime_set_paused(runtime, if (paused) 1 else 0);
}

pub fn isPaused(runtime: *const Runtime) bool {
    return c.mel_runtime_is_paused(runtime) != 0;
}

pub fn reset(runtime: *Runtime, seed: u32) void {
    c.mel_runtime_reset(runtime, seed);
}

/// Render interleaved stereo frames (`stereo.len` must be even). An empty
/// slice is an event-drain call that advances no timeline. Never allocates.
pub fn render(
    runtime: *Runtime,
    stereo: []f32,
    frame_index: u64,
    anchor_ns: u64,
) c_int {
    if ((stereo.len & 1) != 0) return c.MEL_ERR_INVALID;
    const frames = stereo.len / 2;
    if (frames > std.math.maxInt(u32)) return c.MEL_ERR_INVALID;
    var dummy: f32 = 0.0;
    const ptr: [*c]f32 = if (stereo.len == 0) &dummy else stereo.ptr;
    return c.mel_runtime_render(
        runtime,
        ptr,
        @intCast(frames),
        frame_index,
        anchor_ns,
    );
}

/// Render dry spatial mono sources and the non-spatial stereo bus separately.
/// `dry_mono.len` must cover the clamped source count times frames and
/// `source_info.len` must cover the clamped source count. Returns the number
/// of dry sources or a negative mel_result.
pub fn renderBuses(
    runtime: *Runtime,
    stereo_2d: []f32,
    dry_mono: []f32,
    max_sources: u32,
    source_info: []SourceBlock,
    frame_index: u64,
    anchor_ns: u64,
) c_int {
    if ((stereo_2d.len & 1) != 0) return c.MEL_ERR_INVALID;
    const frames: usize = stereo_2d.len / 2;
    if (frames > std.math.maxInt(u32)) return c.MEL_ERR_INVALID;
    const clamped_sources: u32 = @min(max_sources, max_voices);
    if (source_info.len < clamped_sources) return c.MEL_ERR_INVALID;
    if (frames > 0 and clamped_sources > 0) {
        if (clamped_sources > std.math.maxInt(usize) / frames)
            return c.MEL_ERR_INVALID;
        const required = @as(usize, clamped_sources) * frames;
        if (dry_mono.len < required) return c.MEL_ERR_INVALID;
    }
    var dummy_stereo: f32 = 0.0;
    var dummy_dry: f32 = 0.0;
    var dummy_source: SourceBlock = std.mem.zeroes(SourceBlock);
    const stereo_ptr: [*c]f32 = if (stereo_2d.len == 0) &dummy_stereo else stereo_2d.ptr;
    const required_total = @as(usize, clamped_sources) * frames;
    const dry_ptr: [*c]f32 = if (required_total == 0) &dummy_dry else dry_mono.ptr;
    const source_ptr: [*c]SourceBlock = if (clamped_sources == 0) &dummy_source else source_info.ptr;
    return c.mel_runtime_render_buses(
        runtime,
        stereo_ptr,
        dry_ptr,
        max_sources,
        source_ptr,
        @intCast(frames),
        frame_index,
        anchor_ns,
    );
}

pub fn getStats(runtime: *const Runtime) RuntimeStats {
    var stats: RuntimeStats = undefined;
    c.mel_runtime_get_stats(runtime, &stats);
    return stats;
}

pub fn getVoiceInfo(runtime: *const Runtime, voice_index: u32) ?VoiceInfo {
    var info: VoiceInfo = undefined;
    if (c.mel_runtime_get_voice_info(runtime, voice_index, &info) != c.MEL_OK)
        return null;
    return info;
}

pub fn currentVoiceLevel(runtime: *const Runtime, voice_index: u32) f32 {
    return c.mel_runtime_current_voice_level(runtime, voice_index);
}
