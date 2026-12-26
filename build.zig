// SPDX-License-Identifier: MPL-2.0
const std = @import("std");

const c_flags = &.{ "-std=c11", "-Wall", "-Wextra", "-Wpedantic" };
const core_sources = &.{
    "src/melos_runtime.c",
    "src/melos_dsp.c",
};

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const build_tools = b.option(bool, "tools", "Build melos_bake offline tool") orelse true;

    // Zig 0.17 removed @cImport; translate the public header into a module.
    const translate_c = b.addTranslateC(.{
        .root_source_file = b.path("include/melos.h"),
        .target = target,
        .optimize = optimize,
    });
    translate_c.addIncludePath(b.path("include"));
    const c_mod = translate_c.addModule("melos_c");

    // Core static C library. It has no dependency on Echeia, Steam Audio,
    // Polychroma, or an OS audio backend.
    const lib_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    lib_mod.addIncludePath(b.path("include"));
    lib_mod.addCSourceFiles(.{ .files = core_sources, .flags = c_flags });
    if (target.result.os.tag != .windows) {
        lib_mod.linkSystemLibrary("m", .{});
    }
    const lib = b.addLibrary(.{
        .name = "melos",
        .linkage = .static,
        .root_module = lib_mod,
    });
    b.installArtifact(lib);
    lib.installHeader(b.path("include/melos.h"), "melos.h");

    // Zig binding module wraps the translated header and links the C library.
    const mod = b.addModule("melos", .{
        .root_source_file = b.path("bindings/melos.zig"),
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    mod.addImport("melos_c", c_mod);
    mod.addIncludePath(b.path("include"));
    mod.linkLibrary(lib);

    // Optional adapter headers are installed for consumers that compile the
    // adapter against their own Echeia/Steam dependency.
    b.installFile("integrations/echeia/melos_echeia.h", "include/melos_echeia.h");
    b.installFile("integrations/steam/melos_steam.h", "include/melos_steam.h");

    if (build_tools) {
        const bake_mod = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        });
        bake_mod.addIncludePath(b.path("include"));
        bake_mod.addCSourceFile(.{
            .file = b.path("tools/melos_bake.c"),
            .flags = c_flags,
        });
        bake_mod.linkLibrary(lib);
        const bake = b.addExecutable(.{
            .name = "melos_bake",
            .root_module = bake_mod,
        });
        b.installArtifact(bake);
    }

    // Zig binding tests.
    const zig_tests = b.addTest(.{
        .root_module = b.createModule(.{
            .root_source_file = b.path("tests/melos_zig_test.zig"),
            .target = target,
            .optimize = optimize,
        }),
    });
    zig_tests.root_module.addImport("melos", mod);
    const run_zig_tests = b.addRunArtifact(zig_tests);

    // Core C tests link the static library.
    const c_test_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    c_test_mod.addIncludePath(b.path("include"));
    c_test_mod.addCSourceFile(.{
        .file = b.path("tests/test_melos.c"),
        .flags = c_flags,
    });
    c_test_mod.linkLibrary(lib);
    const c_tests = b.addExecutable(.{
        .name = "test_melos",
        .root_module = c_test_mod,
    });
    const run_c_tests = b.addRunArtifact(c_tests);

    // Optional module contract tests (Steam contract + pure core).
    const mod_test_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    mod_test_mod.addIncludePath(b.path("include"));
    mod_test_mod.addIncludePath(b.path("integrations/steam"));
    mod_test_mod.addCSourceFile(.{
        .file = b.path("integrations/steam/melos_steam.c"),
        .flags = c_flags,
    });
    mod_test_mod.addCSourceFile(.{
        .file = b.path("tests/test_melos_modules.c"),
        .flags = c_flags,
    });
    mod_test_mod.linkLibrary(lib);
    const mod_tests = b.addExecutable(.{
        .name = "test_melos_modules",
        .root_module = mod_test_mod,
    });
    const run_mod_tests = b.addRunArtifact(mod_tests);

    const test_step = b.step("test", "Run core, binding, and module tests");
    test_step.dependOn(&run_zig_tests.step);
    test_step.dependOn(&run_c_tests.step);
    test_step.dependOn(&run_mod_tests.step);
}
