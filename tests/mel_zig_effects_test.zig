// SPDX-License-Identifier: MPL-2.0
const std = @import("std");
const effects = @import("melos_effects");

test "effects binding exposes defaults and lifecycle" {
    const config = effects.defaultConfig();
    _ = config;
    var err: [128]u8 = undefined;
    const handle = effects.create(48000, err[0..]);
    try std.testing.expect(handle != null);
    effects.destroy(handle);
}
