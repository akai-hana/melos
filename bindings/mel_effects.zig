// SPDX-License-Identifier: MPL-2.0
//! Thin Zig binding for the optional Melos effects module.

pub const mel_c = @import("mel_c");
pub const c = @import("mel_effects_c");

pub const Runtime = mel_c.mel_runtime;
pub const Config = c.mel_effects_config;
pub const Effects = c.mel_effects;

pub fn defaultConfig() Config {
    var config: Config = undefined;
    c.mel_effects_config_default(&config);
    return config;
}

pub fn create(sample_rate: u32, err: ?[]u8) ?*Effects {
    var err_ptr: [*c]u8 = null;
    var err_cap: usize = 0;
    if (err) |slice| {
        if (slice.len > 0) {
            err_ptr = slice.ptr;
            err_cap = slice.len;
        }
    }
    const effects = c.mel_effects_create(sample_rate, err_ptr, err_cap);
    if (effects == null) return null;
    return @ptrCast(effects);
}

pub fn destroy(effects: ?*Effects) void {
    c.mel_effects_destroy(effects);
}

pub fn configure(effects: *Effects, config: *const Config) c_int {
    return c.mel_effects_configure(effects, config);
}

pub fn attach(effects: *Effects, runtime: *Runtime) c_int {
    return c.mel_effects_attach(effects, @ptrCast(runtime));
}

pub fn detach(effects: ?*Effects) void {
    c.mel_effects_detach(effects);
}

pub fn duck(effects: ?*Effects, depth: f32, seconds: f32) void {
    c.mel_effects_duck(effects, depth, seconds);
}
