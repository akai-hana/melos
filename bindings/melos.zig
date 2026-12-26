// SPDX-License-Identifier: MPL-2.0
//! Thin Zig binding for Melos.
//!
//! The C core is compiled into this module by `build.zig`; consumers only need
//! to import `melos` and link libc. Optional Echeia/Steam adapters live outside
//! the core dependency graph.

const std = @import("std");

pub const c = @import("melos_c");

pub const Runtime = c.melos_runtime;
pub const Patch = c.melos_patch;
pub const Sample = c.melos_sample;
pub const Event = c.melos_event;
pub const LayerConfig = c.melos_layer_config;
pub const EffectsConfig = c.melos_effects_config;
pub const RuntimeConfig = c.melos_runtime_config;
pub const RuntimeStats = c.melos_runtime_stats;
pub const SourceBlock = c.melos_source_block;

pub const max_voices: u32 = c.MELOS_MAX_VOICES;
pub const max_patches: u32 = c.MELOS_MAX_PATCHES;
pub const max_samples: u32 = c.MELOS_MAX_SAMPLES;
pub const max_layers: u32 = c.MELOS_MAX_LAYERS;
pub const max_partials: u32 = c.MELOS_MAX_PARTIALS;
pub const max_event_params: u32 = c.MELOS_MAX_EVENT_PARAMS;

pub const patch_modal: u32 = c.MELOS_PATCH_MODAL;
pub const patch_freeze: u32 = c.MELOS_PATCH_FREEZE;
pub const patch_fm_buzz: u32 = c.MELOS_PATCH_FM_BUZZ;
pub const patch_tone: u32 = c.MELOS_PATCH_TONE;
pub const patch_noise: u32 = c.MELOS_PATCH_NOISE;
pub const patch_sample: u32 = c.MELOS_PATCH_SAMPLE;

pub const layer_sub: u32 = c.MELOS_LAYER_SUB;
pub const layer_arp: u32 = c.MELOS_LAYER_ARP;
pub const layer_pad: u32 = c.MELOS_LAYER_PAD;
pub const layer_perc: u32 = c.MELOS_LAYER_PERC;

pub const control_intensity: u32 = c.MELOS_CONTROL_INTENSITY;
pub const control_hook_tension: u32 = c.MELOS_CONTROL_HOOK_TENSION;
pub const control_combat: u32 = c.MELOS_CONTROL_COMBAT;
pub const control_speed: u32 = c.MELOS_CONTROL_SPEED;
pub const control_master_gain: u32 = c.MELOS_CONTROL_MASTER_GAIN;
pub const control_music_gain: u32 = c.MELOS_CONTROL_MUSIC_GAIN;

pub const event_play: u32 = c.MELOS_EVENT_PLAY;
pub const event_duck: u32 = c.MELOS_EVENT_DUCK;

pub const event_flag_duck_music: u32 = c.MELOS_EVENT_FLAG_DUCK_MUSIC;
pub const event_flag_urgent: u32 = c.MELOS_EVENT_FLAG_URGENT;
pub const event_flag_music: u32 = c.MELOS_EVENT_FLAG_MUSIC;
pub const event_flag_spatial: u32 = c.MELOS_EVENT_FLAG_SPATIAL;
pub const patch_flag_music: u32 = c.MELOS_PATCH_FLAG_MUSIC;

pub const ok: c_int = c.MELOS_OK;
pub const err_invalid: c_int = c.MELOS_ERR_INVALID;
pub const err_full: c_int = c.MELOS_ERR_FULL;
pub const err_unsupported: c_int = c.MELOS_ERR_UNSUPPORTED;

pub const version_major: u32 = c.MELOS_VERSION_MAJOR;
pub const version_minor: u32 = c.MELOS_VERSION_MINOR;
pub const version_patch: u32 = c.MELOS_VERSION_PATCH;
pub const version_string: []const u8 = c.MELOS_VERSION_STRING;

pub fn defaultConfig() RuntimeConfig {
    var config: RuntimeConfig = undefined;
    c.melos_runtime_config_default(&config);
    return config;
}

pub fn defaultPatch() Patch {
    var patch: Patch = undefined;
    c.melos_patch_default(&patch);
    return patch;
}

pub fn defaultEffects() EffectsConfig {
    var effects: EffectsConfig = undefined;
    c.melos_effects_config_default(&effects);
    return effects;
}

/// Create a runtime. `sample_rate` 0 falls back to config.sample_rate.
/// Returns null on invalid configuration or allocation failure.
pub fn create(config: ?*const RuntimeConfig, sample_rate: u32) ?*Runtime {
    const raw: [*c]const RuntimeConfig = if (config) |ptr| ptr else null;
    const runtime = c.melos_runtime_create(raw, sample_rate, null, 0);
    if (runtime == null) return null;
    return @ptrCast(runtime);
}

pub fn createWithError(config: ?*const RuntimeConfig, sample_rate: u32, err: []u8) ?*Runtime {
    const raw: [*c]const RuntimeConfig = if (config) |ptr| ptr else null;
    const ptr: [*c]u8 = if (err.len == 0) null else err.ptr;
    const runtime = c.melos_runtime_create(raw, sample_rate, ptr, @intCast(err.len));
    if (runtime == null) return null;
    return @ptrCast(runtime);
}

pub fn destroy(runtime: *Runtime) void {
    c.melos_runtime_destroy(runtime);
}

pub fn sampleRate(runtime: *const Runtime) u32 {
    return c.melos_runtime_sample_rate(runtime);
}

pub fn maxVoices(runtime: *const Runtime) u32 {
    return c.melos_runtime_max_voices(runtime);
}

pub fn registerPatch(runtime: *Runtime, patch: *const Patch) c_int {
    return c.melos_runtime_register_patch(runtime, patch);
}

pub fn registerSample(runtime: *Runtime, sample: *const Sample) c_int {
    return c.melos_runtime_register_sample(runtime, sample);
}

pub fn configureScore(
    runtime: *Runtime,
    bpm: f32,
    beats_per_bar: u32,
    steps_per_beat: u32,
    layers: []const LayerConfig,
) c_int {
    if (layers.len > c.MELOS_MAX_LAYERS) return c.MELOS_ERR_INVALID;
    const ptr: [*c]const LayerConfig = if (layers.len == 0) null else layers.ptr;
    return c.melos_runtime_configure_score(
        runtime,
        bpm,
        beats_per_bar,
        steps_per_beat,
        ptr,
        @intCast(layers.len),
    );
}

pub fn configureEffects(runtime: *Runtime, effects: *const EffectsConfig) c_int {
    return c.melos_runtime_configure_effects(runtime, effects);
}

pub fn postEvent(runtime: *Runtime, event: *const Event) c_int {
    return c.melos_runtime_post_event(runtime, event);
}

pub fn play(
    runtime: *Runtime,
    patch_id: u32,
    velocity: f32,
    pitch: f32,
    priority: i32,
    flags: u32,
    seed: u32,
    timestamp_ns: u64,
) c_int {
    return c.melos_runtime_play(
        runtime,
        patch_id,
        velocity,
        pitch,
        priority,
        flags,
        seed,
        timestamp_ns,
    );
}

pub fn setControl(runtime: *Runtime, control: u32, value: f32) void {
    c.melos_runtime_set_control(runtime, control, value);
}

pub fn getControl(runtime: *const Runtime, control: u32) f32 {
    return c.melos_runtime_get_control(runtime, control);
}

pub fn setPaused(runtime: *Runtime, paused: bool) void {
    c.melos_runtime_set_paused(runtime, if (paused) 1 else 0);
}

pub fn isPaused(runtime: *const Runtime) bool {
    return c.melos_runtime_is_paused(runtime) != 0;
}

pub fn reset(runtime: *Runtime, seed: u32) void {
    c.melos_runtime_reset(runtime, seed);
}

pub fn duck(runtime: *Runtime, depth: f32, seconds: f32) void {
    c.melos_runtime_duck(runtime, depth, seconds);
}

/// Render interleaved stereo frames (`stereo.len` must be even). An empty
/// slice is an event-drain call that advances no timeline. Never allocates.
pub fn render(
    runtime: *Runtime,
    stereo: []f32,
    frame_index: u64,
    anchor_ns: u64,
    master_gain: f32,
) c_int {
    if ((stereo.len & 1) != 0) return c.MELOS_ERR_INVALID;
    const frames = stereo.len / 2;
    if (frames > std.math.maxInt(u32)) return c.MELOS_ERR_INVALID;
    var dummy: f32 = 0.0;
    const ptr: [*c]f32 = if (stereo.len == 0) &dummy else stereo.ptr;
    return c.melos_runtime_render(
        runtime,
        ptr,
        @intCast(frames),
        frame_index,
        anchor_ns,
        master_gain,
    );
}

/// Render dry spatial mono sources and the non-spatial stereo bus separately.
/// `dry_mono.len` must be at least max_sources * frames and `source_info.len`
/// at least max_sources. Returns the number of spatial sources or a negative
/// melos_result.
pub fn renderBuses(
    runtime: *Runtime,
    stereo_2d: []f32,
    dry_mono: []f32,
    max_sources: u32,
    source_info: []SourceBlock,
    frame_index: u64,
    anchor_ns: u64,
    master_gain: f32,
) c_int {
    if ((stereo_2d.len & 1) != 0) return c.MELOS_ERR_INVALID;
    if (max_sources > c.MELOS_MAX_VOICES) return c.MELOS_ERR_INVALID;
    if (source_info.len < max_sources) return c.MELOS_ERR_INVALID;
    const frames: usize = stereo_2d.len / 2;
    if (frames > std.math.maxInt(u32)) return c.MELOS_ERR_INVALID;
    if (max_sources > 0 and frames > std.math.maxInt(usize) / @as(usize, max_sources)) return c.MELOS_ERR_INVALID;
    const required = @as(usize, max_sources) * frames;
    if (dry_mono.len < required) return c.MELOS_ERR_INVALID;
    var dummy_stereo: f32 = 0.0;
    var dummy_dry: f32 = 0.0;
    var dummy_source: SourceBlock = std.mem.zeroes(SourceBlock);
    const stereo_ptr: [*c]f32 = if (stereo_2d.len == 0) &dummy_stereo else stereo_2d.ptr;
    const dry_ptr: [*c]f32 = if (required == 0) &dummy_dry else dry_mono.ptr;
    const source_ptr: [*c]SourceBlock = if (max_sources == 0) &dummy_source else source_info.ptr;
    return c.melos_runtime_render_buses(
        runtime,
        stereo_ptr,
        dry_ptr,
        max_sources,
        source_ptr,
        @intCast(frames),
        frame_index,
        anchor_ns,
        master_gain,
    );
}

pub fn getStats(runtime: *const Runtime) RuntimeStats {
    var stats: RuntimeStats = undefined;
    c.melos_runtime_get_stats(runtime, &stats);
    return stats;
}

pub fn currentVoiceLevel(runtime: *const Runtime, voice_index: u32) f32 {
    return c.melos_runtime_current_voice_level(runtime, voice_index);
}
