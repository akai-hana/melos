// SPDX-License-Identifier: MPL-2.0
const std = @import("std");

const c_flags = &.{ "-std=c11", "-Wall", "-Wextra", "-Wpedantic", "-Werror" };

const core_sources = [_][]const u8{
    "src/mel_util.c",
    "src/mel_runtime.c",
    "src/mel_events.c",
    "src/mel_voice.c",
    "src/mel_mix.c",
    "src/mel_synth.c",
};

fn linkMath(module: *std.Build.Module, target: std.Build.ResolvedTarget) void {
    if (target.result.os.tag != .windows) {
        module.linkSystemLibrary("m", .{});
    }
}

fn addCTest(
    b: *std.Build,
    target: std.Build.ResolvedTarget,
    optimize: std.builtin.OptimizeMode,
    name: []const u8,
    sources: []const []const u8,
    libs: []const *std.Build.Step.Compile,
) *std.Build.Step.Run {
    const exe = b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        }),
    });
    exe.root_module.addIncludePath(b.path("include"));
    exe.root_module.addIncludePath(b.path("src"));
    exe.root_module.addCSourceFiles(.{ .files = sources, .flags = c_flags });
    for (libs) |lib| exe.root_module.linkLibrary(lib);
    linkMath(exe.root_module, target);
    return b.addRunArtifact(exe);
}

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    const enable_score = b.option(bool, "score", "Build the optional step-sequencer module") orelse true;
    const enable_effects = b.option(bool, "effects", "Build the optional effects module") orelse true;
    const build_tools = b.option(bool, "tools", "Build the mel_bake and mel_bench offline tools") orelse false;
    const build_examples = b.option(bool, "examples", "Build bundled examples") orelse true;
    const build_tests = b.option(bool, "tests", "Build and run tests") orelse true;
    if (build_tools and !(enable_score and enable_effects)) {
        std.debug.panic("the mel_bake tool requires both score and effects modules", .{});
    }

    // Core C library.
    const core_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    core_mod.addIncludePath(b.path("include"));
    core_mod.addCSourceFiles(.{ .files = &core_sources, .flags = c_flags });
    linkMath(core_mod, target);
    const melos_lib = b.addLibrary(.{
        .name = "melos",
        .linkage = .static,
        .root_module = core_mod,
    });
    b.installArtifact(melos_lib);
    melos_lib.installHeader(b.path("include/mel.h"), "mel.h");

    // Translated C headers for the Zig bindings.
    const translate_core = b.addTranslateC(.{
        .root_source_file = b.path("include/mel.h"),
        .target = target,
        .optimize = optimize,
    });
    translate_core.addIncludePath(b.path("include"));
    const mel_c = translate_core.addModule("mel_c");

    const melos_mod = b.addModule("melos", .{
        .root_source_file = b.path("bindings/mel.zig"),
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    melos_mod.addImport("mel_c", mel_c);
    melos_mod.addIncludePath(b.path("include"));
    melos_mod.linkLibrary(melos_lib);

    var mel_score_lib: ?*std.Build.Step.Compile = null;
    var melos_score_mod: ?*std.Build.Module = null;
    if (enable_score) {
        const score_mod = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        });
        score_mod.addIncludePath(b.path("include"));
        score_mod.addIncludePath(b.path("src"));
        const score_sources = [_][]const u8{"src/mel_score.c"};
        score_mod.addCSourceFiles(.{ .files = &score_sources, .flags = c_flags });
        score_mod.linkLibrary(melos_lib);
        linkMath(score_mod, target);
        const lib = b.addLibrary(.{
            .name = "mel_score",
            .linkage = .static,
            .root_module = score_mod,
        });
        b.installArtifact(lib);
        lib.installHeader(b.path("include/mel_score.h"), "mel_score.h");
        b.installFile("man/mel_score.3", "share/man/man3/mel_score.3");
        mel_score_lib = lib;

        const translate_score = b.addTranslateC(.{
            .root_source_file = b.path("include/mel_score.h"),
            .target = target,
            .optimize = optimize,
        });
        translate_score.addIncludePath(b.path("include"));
        const mel_score_c = translate_score.addModule("mel_score_c");

        const score_binding = b.addModule("melos_score", .{
            .root_source_file = b.path("bindings/mel_score.zig"),
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        });
        score_binding.addImport("mel_c", mel_c);
        score_binding.addImport("mel_score_c", mel_score_c);
        score_binding.addIncludePath(b.path("include"));
        score_binding.addIncludePath(b.path("src"));
        score_binding.linkLibrary(lib);
        melos_score_mod = score_binding;
    }

    var mel_effects_lib: ?*std.Build.Step.Compile = null;
    var melos_effects_mod: ?*std.Build.Module = null;
    if (enable_effects) {
        const effects_mod = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        });
        effects_mod.addIncludePath(b.path("include"));
        effects_mod.addIncludePath(b.path("src"));
        const effects_sources = [_][]const u8{"src/mel_effects.c"};
        effects_mod.addCSourceFiles(.{ .files = &effects_sources, .flags = c_flags });
        effects_mod.linkLibrary(melos_lib);
        linkMath(effects_mod, target);
        const lib = b.addLibrary(.{
            .name = "mel_effects",
            .linkage = .static,
            .root_module = effects_mod,
        });
        b.installArtifact(lib);
        lib.installHeader(b.path("include/mel_effects.h"), "mel_effects.h");
        b.installFile("man/mel_effects.3", "share/man/man3/mel_effects.3");
        mel_effects_lib = lib;

        const translate_effects = b.addTranslateC(.{
            .root_source_file = b.path("include/mel_effects.h"),
            .target = target,
            .optimize = optimize,
        });
        translate_effects.addIncludePath(b.path("include"));
        const mel_effects_c = translate_effects.addModule("mel_effects_c");

        const effects_binding = b.addModule("melos_effects", .{
            .root_source_file = b.path("bindings/mel_effects.zig"),
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        });
        effects_binding.addImport("mel_c", mel_c);
        effects_binding.addImport("mel_effects_c", mel_effects_c);
        effects_binding.addIncludePath(b.path("include"));
        effects_binding.addIncludePath(b.path("src"));
        effects_binding.linkLibrary(lib);
        melos_effects_mod = effects_binding;
    }

    // Installed documentation and manpage.
    b.installFile("man/mel.3", "share/man/man3/mel.3");
    b.installFile("README.md", "share/doc/melos/README.md");
    b.installFile("LICENSE", "share/doc/melos/LICENSE");
    b.installFile("CHANGELOG.md", "share/doc/melos/CHANGELOG.md");
    b.installFile("docs/VALIDATION.md", "share/doc/melos/docs/VALIDATION.md");
    b.installFile("docs/STABILITY.md", "share/doc/melos/docs/STABILITY.md");

    const test_step = b.step("test", "Run C and Zig tests");
    const example_step = b.step("example", "Build bundled examples");
    const tool_step = b.step("tools", "Build bundled tools");

    if (build_tests) {
        const zig_tests = b.addTest(.{
            .root_module = b.createModule(.{
                .root_source_file = b.path("tests/mel_zig_test.zig"),
                .target = target,
                .optimize = optimize,
            }),
        });
        zig_tests.root_module.addImport("melos", melos_mod);
        test_step.dependOn(&b.addRunArtifact(zig_tests).step);

        if (melos_score_mod) |score_binding| {
            const score_zig_tests = b.addTest(.{
                .root_module = b.createModule(.{
                    .root_source_file = b.path("tests/mel_zig_score_test.zig"),
                    .target = target,
                    .optimize = optimize,
                }),
            });
            score_zig_tests.root_module.addImport("melos_score", score_binding);
            test_step.dependOn(&b.addRunArtifact(score_zig_tests).step);
        }
        if (melos_effects_mod) |effects_binding| {
            const effects_zig_tests = b.addTest(.{
                .root_module = b.createModule(.{
                    .root_source_file = b.path("tests/mel_zig_effects_test.zig"),
                    .target = target,
                    .optimize = optimize,
                }),
            });
            effects_zig_tests.root_module.addImport("melos_effects", effects_binding);
            test_step.dependOn(&b.addRunArtifact(effects_zig_tests).step);
        }

        const core_libs = [_]*std.Build.Step.Compile{melos_lib};

        const test_mel_sources = [_][]const u8{"tests/test_mel.c"};
        test_step.dependOn(&addCTest(
            b,
            target,
            optimize,
            "test_mel",
            &test_mel_sources,
            &core_libs,
        ).step);
        const neutral_sources = [_][]const u8{"tests/test_neutral_core.c"};
        test_step.dependOn(&addCTest(
            b,
            target,
            optimize,
            "test_neutral_core",
            &neutral_sources,
            &core_libs,
        ).step);
        if (mel_score_lib) |score_lib| {
            var score_libs = [_]*std.Build.Step.Compile{ score_lib, melos_lib };
            const score_sources = [_][]const u8{"tests/test_score.c"};
            test_step.dependOn(&addCTest(
                b,
                target,
                optimize,
                "test_score",
                &score_sources,
                &score_libs,
            ).step);
        }
        if (mel_effects_lib) |effects_lib| {
            var effects_libs = [_]*std.Build.Step.Compile{ effects_lib, melos_lib };
            const effects_sources = [_][]const u8{"tests/test_effects.c"};
            test_step.dependOn(&addCTest(
                b,
                target,
                optimize,
                "test_effects",
                &effects_sources,
                &effects_libs,
            ).step);
        }

        // The limits override test intentionally compiles against a reduced
        // capacity ABI instead of linking the normal library.
        const limits_exe = b.addExecutable(.{
            .name = "test_limits_override",
            .root_module = b.createModule(.{
                .target = target,
                .optimize = optimize,
                .link_libc = true,
            }),
        });
        limits_exe.root_module.addIncludePath(b.path("include"));
        limits_exe.root_module.addIncludePath(b.path("src"));
        limits_exe.root_module.addCSourceFiles(.{
            .files = &core_sources,
            .flags = c_flags,
        });
        const limits_flags = [_][]const u8{
            "MEL_MAX_VOICES=4",
            "MEL_MAX_PATCHES=3",
            "MEL_MAX_SAMPLES=2",
            "MEL_MAX_PARTIALS=2",
            "MEL_MAX_STEPS=8",
            "MEL_MAX_TRACKS=2",
            "MEL_GENERATOR_STATE_SIZE=2",
            "MEL_EVENT_QUEUE_CAPACITY=8",
            "MEL_PENDING_EVENTS=4",
            "MEL_DRAIN_BUDGET=2",
            "MEL_SAMPLE_RATE_MIN=6000",
            "MEL_SAMPLE_RATE_MAX=96000",
            "MEL_DEFAULT_BLOCK_FRAMES=16",
        };
        for (limits_flags) |flag| {
            const eq = std.mem.indexOfScalar(u8, flag, '=').?;
            limits_exe.root_module.addCMacro(flag[0..eq], flag[eq + 1 ..]);
        }
        if (enable_score) {
            limits_exe.root_module.addCMacro("MEL_TEST_WITH_SCORE", "1");
            const limit_score = [_][]const u8{"src/mel_score.c"};
            limits_exe.root_module.addCSourceFiles(.{
                .files = &limit_score,
                .flags = c_flags,
            });
        }
        const limits_test = [_][]const u8{"tests/test_limits_override.c"};
        limits_exe.root_module.addCSourceFiles(.{
            .files = &limits_test,
            .flags = c_flags,
        });
        linkMath(limits_exe.root_module, target);
        test_step.dependOn(&b.addRunArtifact(limits_exe).step);

        // The no-allocation test needs GNU ld --wrap support; CMake runs it on
        // Linux toolchains where that option is available.
    }

    if (build_examples) {
        const minimal_sources = [_][]const u8{"examples/minimal_synth.c"};
        const custom_sources = [_][]const u8{"examples/custom_generator.c"};
        // Build the examples as standalone artifacts instead of running them.
        const ex1 = b.addExecutable(.{
            .name = "mel_example_minimal_synth",
            .root_module = b.createModule(.{
                .target = target,
                .optimize = optimize,
                .link_libc = true,
            }),
        });
        ex1.root_module.addIncludePath(b.path("include"));
        ex1.root_module.addCSourceFiles(.{
            .files = &minimal_sources,
            .flags = c_flags,
        });
        ex1.root_module.linkLibrary(melos_lib);
        linkMath(ex1.root_module, target);
        example_step.dependOn(&ex1.step);

        const ex2 = b.addExecutable(.{
            .name = "mel_example_custom_generator",
            .root_module = b.createModule(.{
                .target = target,
                .optimize = optimize,
                .link_libc = true,
            }),
        });
        ex2.root_module.addIncludePath(b.path("include"));
        ex2.root_module.addCSourceFiles(.{
            .files = &custom_sources,
            .flags = c_flags,
        });
        ex2.root_module.linkLibrary(melos_lib);
        linkMath(ex2.root_module, target);
        example_step.dependOn(&ex2.step);
        b.installFile("examples/minimal_synth.c", "share/doc/melos/examples/minimal_synth.c");
        b.installFile("examples/custom_generator.c", "share/doc/melos/examples/custom_generator.c");

        if (mel_score_lib != null and mel_effects_lib != null) {
            const score_example_sources = [_][]const u8{"examples/score_effects.c"};
            const ex3 = b.addExecutable(.{
                .name = "mel_example_score_effects",
                .root_module = b.createModule(.{
                    .target = target,
                    .optimize = optimize,
                    .link_libc = true,
                }),
            });
            ex3.root_module.addIncludePath(b.path("include"));
            ex3.root_module.addCSourceFiles(.{
                .files = &score_example_sources,
                .flags = c_flags,
            });
            ex3.root_module.linkLibrary(mel_score_lib.?);
            ex3.root_module.linkLibrary(mel_effects_lib.?);
            ex3.root_module.linkLibrary(melos_lib);
            linkMath(ex3.root_module, target);
            example_step.dependOn(&ex3.step);
            if (build_tests) test_step.dependOn(&ex3.step);
            b.installFile("examples/score_effects.c", "share/doc/melos/examples/score_effects.c");
        }
        if (build_tests) {
            test_step.dependOn(&ex1.step);
            test_step.dependOn(&ex2.step);
        }
    }

    if (build_tools) {
        const tool_sources = [_][]const u8{"tools/mel_bake.c"};
        const tool_exe = b.addExecutable(.{
            .name = "mel_bake",
            .root_module = b.createModule(.{
                .target = target,
                .optimize = optimize,
                .link_libc = true,
            }),
        });
        tool_exe.root_module.addIncludePath(b.path("include"));
        tool_exe.root_module.addCSourceFiles(.{
            .files = &tool_sources,
            .flags = c_flags,
        });
        tool_exe.root_module.linkLibrary(mel_score_lib.?);
        tool_exe.root_module.linkLibrary(mel_effects_lib.?);
        tool_exe.root_module.linkLibrary(melos_lib);
        linkMath(tool_exe.root_module, target);
        b.installArtifact(tool_exe);
        tool_step.dependOn(&tool_exe.step);

        const bench_sources = [_][]const u8{"tools/mel_bench.c"};
        const bench_exe = b.addExecutable(.{
            .name = "mel_bench",
            .root_module = b.createModule(.{
                .target = target,
                .optimize = optimize,
                .link_libc = true,
            }),
        });
        bench_exe.root_module.addIncludePath(b.path("include"));
        bench_exe.root_module.addCSourceFiles(.{
            .files = &bench_sources,
            .flags = c_flags,
        });
        bench_exe.root_module.linkLibrary(mel_effects_lib.?);
        bench_exe.root_module.linkLibrary(melos_lib);
        linkMath(bench_exe.root_module, target);
        b.installArtifact(bench_exe);
        tool_step.dependOn(&bench_exe.step);
    }
}
