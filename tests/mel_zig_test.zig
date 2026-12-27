// SPDX-License-Identifier: MPL-2.0
const std = @import("std");
const melos = @import("melos");

fn buildRuntime(rate: u32) !*melos.Runtime {
    var cfg = melos.defaultConfig();
    cfg.max_voices = 16;
    cfg.seed = 7;
    const rt = melos.create(&cfg, rate) orelse return error.CreateFailed;
    var patch = melos.defaultPatch();
    patch.id = 1;
    patch.kind = melos.patch_modal;
    patch.flags = melos.patch_flag_music;
    patch.base_freq = 220.0;
    patch.duration_s = 0.2;
    patch.gain = 0.4;
    try std.testing.expectEqual(melos.ok, melos.registerPatch(rt, &patch));
    var layer = std.mem.zeroes(melos.LayerConfig);
    layer.patch_id = 1;
    layer.role = melos.layer_arp;
    layer.step_mask = 0x5555;
    layer.steps = 16;
    layer.gain = 0.4;
    layer.base_freq = 220.0;
    try std.testing.expectEqual(melos.ok, melos.configureScore(rt, 120.0, 4, 4, &.{layer}));
    var fx = melos.defaultEffects();
    fx.delay_mix = 0.2;
    fx.drive = 1.2;
    try std.testing.expectEqual(melos.ok, melos.configureEffects(rt, &fx));
    return rt;
}

test "binding version and limits" {
    try std.testing.expectEqualStrings("0.2.0", melos.version_string);
    const limits = melos.getLimits();
    try std.testing.expectEqual(melos.max_voices, limits.max_voices);
    try std.testing.expectEqual(melos.max_patches, limits.max_patches);
    try std.testing.expect(limits.max_steps >= 32);
}

test "binding create, play, render, pause and reset" {
    const rt = try buildRuntime(8000);
    defer melos.destroy(rt);
    try std.testing.expectEqual(@as(u32, 8000), melos.sampleRate(rt));
    try std.testing.expectEqual(@as(u32, 16), melos.maxVoices(rt));

    try std.testing.expectEqual(melos.ok, melos.play(rt, 1, 1.0, 1.0, 10, 0, 3, 0));
    var block: [512]f32 = @splat(0);
    try std.testing.expectEqual(melos.ok, melos.render(rt, &block, 0, 0, 1.0));
    var energy: f32 = 0;
    for (block) |s| {
        try std.testing.expect(std.math.isFinite(s));
        energy += @abs(s);
    }
    try std.testing.expect(energy > 0.001);

    // Zero-frame drain must be accepted and not advance time.
    var empty: [0]f32 = .{};
    try std.testing.expectEqual(melos.ok, melos.render(rt, &empty, 512, 0, 1.0));

    melos.setControl(rt, melos.control_energy, 0.8);
    try std.testing.expectApproxEqAbs(@as(f32, 0.8), melos.getControl(rt, melos.control_energy), 0.001);
    melos.setPaused(rt, true);
    try std.testing.expect(melos.isPaused(rt));
    melos.setPaused(rt, false);
    try std.testing.expect(!melos.isPaused(rt));
    melos.reset(rt, 9);
    try std.testing.expectEqual(melos.ok, melos.render(rt, &empty, 1024, 0, 1.0));
    const stats = melos.getStats(rt);
    try std.testing.expectEqual(@as(u32, 0), stats.active_voices);
}

test "binding rejects mismatched slice lengths" {
    const rt = try buildRuntime(48000);
    defer melos.destroy(rt);
    var odd = [_]f32{ 0.0, 0.0, 0.0 };
    try std.testing.expectEqual(melos.err_invalid, melos.render(rt, &odd, 0, 0, 1.0));
    var stereo: [32]f32 = @splat(0);
    var dry: [4]f32 = @splat(0);
    var sources: [2]melos.SourceBlock = undefined;
    try std.testing.expectEqual(melos.err_invalid, melos.renderBuses(rt, &stereo, &dry, 2, &sources, 0, 0, 1.0));
}
