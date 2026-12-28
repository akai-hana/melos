// SPDX-License-Identifier: MPL-2.0
const std = @import("std");
const melos = @import("melos");

fn buildRuntime(rate: u32) !*melos.Runtime {
    var cfg = melos.defaultConfig();
    cfg.sample_rate = rate;
    cfg.max_voices = 16;
    cfg.seed = 7;
    cfg.master_gain = 1.0;
    var err: [128]u8 = undefined;
    const rt = melos.create(&cfg, err[0..]) orelse return error.CreateFailed;
    var patch = melos.initPatch(1, melos.patch_modal);
    patch.params.modal.partial_count = 2;
    patch.params.modal.stretch = 0.5;
    patch.base_freq = 220.0;
    patch.duration_s = 0.2;
    patch.gain = 0.4;
    try std.testing.expectEqual(melos.ok, melos.registerPatch(rt, &patch));
    var spatial = melos.initPatch(2, melos.patch_tone);
    spatial.flags = melos.patch_flag_spatial;
    spatial.base_freq = 330.0;
    spatial.duration_s = 0.15;
    spatial.gain = 0.3;
    try std.testing.expectEqual(melos.ok, melos.registerPatch(rt, &spatial));
    return rt;
}

test "binding version, limits and messages" {
    try std.testing.expectEqualStrings("1.0.0", melos.version_string);
    try std.testing.expectEqual(@as(u32, 3), melos.abi_version);
    const limits = melos.getLimits();
    try std.testing.expectEqual(melos.max_voices, limits.max_voices);
    try std.testing.expectEqual(melos.max_patches, limits.max_patches);
    try std.testing.expectEqual(melos.max_partials, limits.max_partials);
    try std.testing.expectEqual(melos.max_steps, limits.max_steps);
    try std.testing.expectEqual(@as(u32, 2), limits.bus_count);
    try std.testing.expectEqual(@as(u32, 8), limits.control_count);
    try std.testing.expectEqualStrings("ok", melos.resultMessage(melos.ok));
    try std.testing.expectEqualStrings("invalid argument", melos.resultMessage(melos.err_invalid));
}

test "binding config errors and patch validation" {
    var cfg = melos.defaultConfig();
    cfg.sample_rate = 1;
    var err: [128]u8 = undefined;
    try std.testing.expect(melos.create(&cfg, err[0..]) == null);
    try std.testing.expectEqualStrings("mel: invalid config: sample_rate", std.mem.sliceTo(&err, 0));
    cfg = melos.defaultConfig();
    cfg.max_voices = melos.max_voices + 1;
    try std.testing.expect(melos.create(&cfg, err[0..]) == null);
    try std.testing.expectEqualStrings("mel: invalid config: max_voices", std.mem.sliceTo(&err, 0));

    var patch = melos.initPatch(1, melos.patch_sample);
    try std.testing.expectEqual(melos.err_invalid, melos.validatePatch(&patch));
    patch.params.sample.sample_id = 1;
    try std.testing.expectEqual(melos.ok, melos.validatePatch(&patch));
    var bad = melos.initPatch(0, melos.patch_tone);
    try std.testing.expectEqual(melos.err_invalid, melos.validatePatch(&bad));
    bad = melos.initPatch(1, melos.patch_fm);
    bad.params.fm.ratio = -1.0;
    try std.testing.expectEqual(melos.err_invalid, melos.validatePatch(&bad));
}

test "binding create, play, render, diagnostics, pause and reset" {
    const rt = try buildRuntime(8000);
    defer melos.destroy(rt);
    try std.testing.expectEqual(@as(u32, 8000), melos.sampleRate(rt));
    try std.testing.expectEqual(@as(u32, 16), melos.maxVoices(rt));

    try std.testing.expectEqual(melos.ok, melos.play(rt, 1, 1.0, 1.0, 10, 0, 0, 3, 0));
    var block: [512]f32 = @splat(0);
    try std.testing.expectEqual(melos.ok, melos.render(rt, &block, 0, 0));
    var energy: f32 = 0;
    for (block) |s| {
        try std.testing.expect(std.math.isFinite(s));
        try std.testing.expect(s >= -1.0 and s <= 1.0);
        energy += @abs(s);
    }
    try std.testing.expect(energy > 0.001);

    const info = melos.getVoiceInfo(rt, 0) orelse return error.InfoFailed;
    try std.testing.expectEqual(@as(u32, 1), info.active);
    try std.testing.expectEqual(@as(u32, 1), info.patch_id);
    try std.testing.expect(melos.currentVoiceLevel(rt, 0) > 0.0);
    try std.testing.expect(melos.getVoiceInfo(rt, 16) == null);

    // Zero-frame drain must be accepted and not advance time.
    var empty: [0]f32 = .{};
    const rendered_before = melos.getStats(rt).rendered_frames;
    try std.testing.expectEqual(melos.ok, melos.render(rt, &empty, 512, 0));
    try std.testing.expectEqual(rendered_before, melos.getStats(rt).rendered_frames);

    melos.setControl(rt, melos.control_master_gain, 0.5);
    try std.testing.expectApproxEqAbs(@as(f32, 0.5), melos.getControl(rt, melos.control_master_gain), 0.0001);
    melos.setControl(rt, 1, 0.8);
    try std.testing.expectApproxEqAbs(@as(f32, 0.8), melos.getControl(rt, 1), 0.0001);
    melos.setControl(rt, 99, 0.5);
    try std.testing.expectEqual(@as(f32, 0.0), melos.getControl(rt, 99));

    melos.setPaused(rt, true);
    try std.testing.expect(melos.isPaused(rt));
    melos.setPaused(rt, false);
    try std.testing.expect(!melos.isPaused(rt));
    melos.reset(rt, 9);
    try std.testing.expectEqual(melos.ok, melos.render(rt, &empty, 1024, 0));
    const stats = melos.getStats(rt);
    try std.testing.expectEqual(@as(u32, 0), stats.active_voices);
    const inactive = melos.getVoiceInfo(rt, 0) orelse return error.InfoFailed;
    try std.testing.expectEqual(@as(u32, 0), inactive.active);
    try std.testing.expectEqual(std.math.maxInt(u32), inactive.block_source);
}

test "binding events, custom generator and renderBuses" {
    const rt = try buildRuntime(48000);
    defer melos.destroy(rt);
    var ev = melos.initEventPlay(2, 1.0, 1.0, 5, 1, melos.event_flag_spatial, 9, 0);
    melos.setEventModulation(&ev, 0.2, 1.5, 0.8);
    ev.position = .{ 0.25, -0.5, 0.75 };
    try std.testing.expectEqual(melos.ok, melos.postEvent(rt, &ev));

    var stereo: [64]f32 = @splat(0);
    var dry: [2 * 32]f32 = @splat(0);
    var sources: [2]melos.SourceBlock = undefined;
    const count = melos.renderBuses(rt, stereo[0..], dry[0..], 2, sources[0..], 0, 0);
    try std.testing.expectEqual(@as(c_int, 1), count);
    try std.testing.expectEqual(@as(u32, 2), sources[0].patch_id);
    try std.testing.expectEqual(@as(u32, 1), sources[0].bus);
    try std.testing.expectApproxEqAbs(@as(f32, 0.25), sources[0].position[0], 0.0001);
    var dry_energy: f32 = 0;
    for (dry) |s| {
        try std.testing.expect(std.math.isFinite(s));
        try std.testing.expect(s >= -1.0 and s <= 1.0);
        dry_energy += @abs(s);
    }
    try std.testing.expect(dry_energy > 0.0001);
    var stereo_energy: f32 = 0;
    for (stereo) |s| stereo_energy += @abs(s);
    try std.testing.expectEqual(@as(f32, 0.0), stereo_energy);

    // Mismatched output lengths and odd stereo slices are rejected.
    var odd = [_]f32{ 0.0, 0.0, 0.0 };
    try std.testing.expectEqual(melos.err_invalid, melos.render(rt, &odd, 0, 0));
    var small_stereo: [32]f32 = @splat(0);
    var small_dry: [4]f32 = @splat(0);
    try std.testing.expectEqual(melos.err_invalid, melos.renderBuses(rt, small_stereo[0..], small_dry[0..], 2, sources[0..], 0, 0));
}
