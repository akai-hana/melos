// SPDX-License-Identifier: MPL-2.0
//! Thin Zig binding for the optional Melos step-sequencer module.

const std = @import("std");
pub const mel_c = @import("mel_c");
pub const c = @import("mel_score_c");

pub const Runtime = mel_c.mel_runtime;
pub const StepCallback = c.mel_step_callback;
pub const Step = c.mel_score_step;
pub const Track = c.mel_score_track;
pub const Config = c.mel_score_config;
pub const max_steps: u32 = mel_c.MEL_MAX_STEPS;
pub const max_tracks: u32 = mel_c.MEL_MAX_TRACKS;

pub fn defaultConfig() Config {
    var config: Config = undefined;
    c.mel_score_config_default(&config);
    return config;
}

pub fn attach(
    runtime: *Runtime,
    config: ?*const Config,
) c_int {
    const raw_config: [*c]const Config = if (config) |ptr| ptr else null;
    return c.mel_score_attach(@ptrCast(runtime), raw_config);
}

pub fn detach(runtime: ?*Runtime) void {
    c.mel_score_detach(@ptrCast(runtime));
}

pub fn emptyStep() Step {
    return std.mem.zeroes(Step);
}
