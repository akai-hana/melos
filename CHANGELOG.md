# Changelog

All notable changes to Melos are documented here. The project follows semantic
versioning; the public C ABI is versioned with `MEL_ABI_VERSION`.

## 1.0.2 - 2026-12-29

Patch release with internal simplification and build/test deduplication. No
public API, ABI, behavior, or documented error-string changes.

### Changes

- Bumped version to 1.0.2.
- Simplified and split internal modules for readability while preserving
  deterministic, allocation-free rendering behavior.
- Added `sources.manifest` to deduplicate source, test, example, tool, header,
  documentation, and manual-page lists between CMake and Zig builds.
- Split the core test suite into focused files with shared test helpers.
- Added `_CRT_SECURE_NO_WARNINGS` for MSVC in `tools/mel_bake.c` to fix the
  strict shared-tools CI build.

## 1.0.1 - 2026-12-28

Patch release with documentation and packaging polish.

### Changes

- Bumped version to 1.0.1.
- Added `melos` as a manual-page alias in `man/mel.3` alongside `mel`.

## 1.0.0 - 2026-12-28

First stable release: neutral core, optional score/effects modules, coherent
ABI 3, complete reference docs, measured reference-host CPU validation, and
standalone packaging/CI. `MEL_ABI_VERSION` is `3`; 1.0.0 establishes the
released 1.x API/ABI 3 stability baseline.

### Breaking changes and migration from 0.2.0

- **Version/ABI:** `MEL_VERSION_*` is now 1.0.0 and `MEL_ABI_VERSION` is 3.
  All public structs/enums and function signatures below are ABI 3.
- **Core/module split:** `include/mel.h` is the entire core header. Music
  sequencing moved to optional `include/mel_score.h` + `libmel_score`;
  effects moved to optional `include/mel_effects.h` + `libmel_effects`. A
  consumer can build and link the core without either module or any adapter.
- **Runtime creation:** `mel_runtime_create(const mel_runtime_config *config,
  char *err, size_t err_cap)` replaces the old sample-rate argument. A NULL
  config uses defaults; otherwise `config.sample_rate`, `max_voices`,
  `master_gain`, and `control_smoothing_s` are authoritative. `0` means the
  documented default for sample rate, max voices (`min(32, MEL_MAX_VOICES)`),
  seed, and smoothing; zeroed `master_gain` is mute. Values above
  `MEL_MAX_VOICES` are invalid. Errors are written as standardized
  `mel: invalid config: <field>` or `mel: out of memory` messages with
  `mel_result_message()` for result code text.
- **Master gain:** per-call `master_gain` arguments were removed from
  `mel_runtime_render()` and `mel_runtime_render_buses()`. Master gain comes
  only from `MEL_CONTROL_MASTER_GAIN` (initialized from config and smoothed).
  Render signatures are now
  `mel_runtime_render(rt, out, frames, frame_index, anchor_ns)` and
  `mel_runtime_render_buses(rt, stereo_2d, dry_mono, max_sources,
  source_info, frames, frame_index, anchor_ns)`.
- **Patches:** overloaded per-kind fields were replaced by typed
  `mel_patch_params` union members (`modal`, `transient`, `fm`, `sample`,
  `custom`). `MEL_PATCH_IMPACT` was renamed `MEL_PATCH_TRANSIENT`. Use
  `mel_patch_init()` and `mel_patch_validate()`; registration validates and
  copies patches, replacing duplicate IDs. `MEL_PATCH_FLAG_MUSIC` was removed.
- **Events:** `event_params[]` indices were replaced by named fields (`bus`,
  `brightness_delta`, `decay_scale`, `gain_scale`, `position[3]`, etc.).
  Use `mel_event_init()`, `mel_event_init_play()`, and
  `mel_event_set_modulation()`. Only `MEL_EVENT_PLAY` exists;
  `MEL_EVENT_FLAG_DUCK_MUSIC` and `MEL_EVENT_FLAG_MUSIC` were removed.
  Numeric fields are sanitized at post/trigger time.
- **Controls:** `MEL_CONTROL_MASTER_GAIN` is control 0; IDs 1..7 are
  caller-defined neutral controls. `MEL_CONTROL_COUNT` is 8 and
  `MEL_CONTROL_SLOTS` is the `8u` macro form. `MEL_CONTROL_ENERGY`,
  `MEL_CONTROL_MOD_1..3`, `MEL_CONTROL_MUSIC_GAIN`, built-in music voice
  limits (`max_music_voices`), and built-in duck/effects behavior were removed
  from the core.
- **Score:** built-in layers, roles, arpeggio melody, and energy gating were
  removed. `mel_score` now exposes caller-defined tracks/patterns (including
  explicit A/B patterns), rests, and callback-only sequences. Use
  `mel_score_attach()`/`mel_score_detach()`; a NULL attach detaches and invalid
  configs leave the previous score untouched.
- **Effects:** the core no longer carries a fixed effects chain. The optional
  module has neutral bypass-default stages (delay, chorus, drive, compressor,
  ducking), explicit `mel_effects_create/configure/attach/detach/duck/destroy`,
  and preallocated delay/chorus storage. Custom replacement is available via
  `mel_runtime_set_post_process()`, and the core always sanitizes/limits final
  stereo output afterward.
- **Buses/split render:** generic bus tags `0..MEL_BUS_COUNT-1` are carried by
  events and `mel_source_block` entries. Non-spatial voices from all buses sum
  to stereo; spatial voices emit dry mono split-output sources without master
  gain, post-processing, or the limiter.
- **Diagnostics:** `mel_voice_info` and `mel_runtime_get_voice_info()` were
  added; `mel_runtime_current_voice_level()` reads a published atomic level.
  Diagnostics publish after every rendered block and zero-frame drain.
- **Echeia:** the adapter uses the new create/render/control API, adopts the
  Echeia renderer rate when `runtime.sample_rate == 0`, rejects a non-zero
  mismatch, and ignores block-level master gain in favor of
  `MEL_CONTROL_MASTER_GAIN`.
- **Capacities:** all defaults remain compile-time overridable macros.
  `mel_get_limits()` now reports ABI, bus/control counts, and all capacities of
  the linked build. Changing capacities changes the ABI; CMake exports
  matching definitions to consumers and `melos.pc`.

### Added

- Modular core source layout: `mel_util.c`, `mel_runtime.c`, `mel_events.c`,
  `mel_voice.c`, `mel_mix.c`, and `mel_synth.c`, plus internal hook seams for
  optional modules. `src/mel_dsp.c` was removed.
- Optional `mel_score` and `mel_effects` modules, headers, bindings, tests, and
  man pages.
- `mel_post_process_fn` post-mix callback seam with unconditional final
  output sanitization/clamping.
- Complete reference man pages: `mel.3`, `mel_score.3`, `mel_effects.3`, and
  `mel_echeia.3`; documentation symbol-coverage and manpage-lint tests.
- Neutral examples under `examples/`: minimal synthesis/render loop, custom
  generator, optional score/effects, and optional Echeia adapter.
- CMake package export (`melosConfig.cmake`, `mel::` targets), relocatable
  `melos.pc`, shared/static support, component-aware installs, and
  installed-consumer smoke tests. Zig build/install and bindings were aligned
  with the new API, headers, capacities, modules, and install rules.
- CI workflow covering default/minimal CMake builds, strict `-Werror`,
  sanitizers, Zig, install consumers via CMake and pkg-config, manpage lint,
  documentation coverage, and platform builds on Linux, macOS, and Windows.
- `tools/mel_bench.c`: optional CPU-budget benchmark for core and active
  effects with fixed block/voice scenarios, output validation, and
  `--max-cpu-percent` threshold support.
- `docs/VALIDATION.md` (test/benchmark coverage, reference-host results, and
  host-backend/device validation checklist), `docs/STABILITY.md` (released 1.x
  API/ABI 3 baseline, capacity-override ABI rules, deprecation and experimental
  policy), and `experimental/README.md`.
- Regression tests for config boundaries/error strings, typed patches/events,
  master gain/smoothing, deterministic stealing and diagnostics, timing/pending
  events, zero-frame drains, pause/reset stale events, sample scaling, custom
  generators/sanitization/post-processing, split buses, optional modules, and
  capacity overrides.

### Changed

- Steam Audio contract was moved to `experimental/steam/` and marked
  unimplemented/experimental. It is excluded from default builds, installs,
  public headers, bindings, and the main README feature list. No Steam Audio
  SDK backend is validated.
- README was rewritten as neutral 1.0.0 onboarding; headers remain the
  canonical per-symbol contract and man pages hold the full reference.
- Packaging installs only headers/libraries/man pages/docs/examples for
  actually built components; `mel_bake` and `mel_bench` are optional
  (`MEL_BUILD_TOOLS=ON` or Zig `-Dtools=true`) and the core has no mandatory
  codec dependency. Shared CMake libraries now carry release file version and
  ABI 3 SOVERSION metadata.
- Release status documentation now records measured reference-host CPU
  benchmark results and treats physical device validation explicitly as a
  host-backend responsibility.

### Known limitations

- Reference-host CPU budgets are measured and documented in
  `docs/VALIDATION.md`; portable budgets depend on host/compiler/effects and
  must be measured with `mel_bench`. Melos has no device backend, so physical
  audio-device/low-rate hardware validation is a host-integration
  responsibility and no physical device validation is claimed for this release.
- Steam Audio integration remains an excluded experimental design sketch; no
  functional backend is supplied.
- Baked FLAC/MP3/Opus compression/decoding remains outside the core and tool;
  `mel_bake` writes WAV and hosts decode assets off the render thread.

## 0.2.0 - 2026-12-27

Breaking API generalization release. The package/library/module name remains
`melos`; public C identifiers now use the `mel_` / `MEL_` prefix.

### Added

- `mel_limits` and `mel_get_limits()` to query the compile-time limits of the
  linked library at runtime.
- Compile-time overridable limit macros guarded by `#ifndef` in `include/mel.h`.
- `MEL_PATCH_CUSTOM` patch kind with host-supplied `mel_generator_fn` callback,
  user pointer, and per-voice initial generator state.
- Optional `mel_step_callback` runtime hook for score steps, including when no
  built-in layers are configured.
- Optional pattern B per layer (`pattern_b_mask`, `pattern_b_every_bars`) and
  32-step pattern masks (`MEL_MAX_STEPS` default 32).
- Configurable compressor controls (`compressor_threshold`, `compressor_ratio`)
  in `mel_effects_config`.
- Zig binding support for `limits`, `getLimits()`, custom patch constants, and
  the renamed neutral constants.
- `CHANGELOG.md`.

### Changed

- Renamed public headers and implementation files to the `mel` prefix:
  `mel.h`, `mel_echeia.h`, `mel_steam.h`, `mel_runtime.c`, `mel_dsp.c`, etc.
- Renamed public identifiers from `melos_*` / `MELOS_*` to `mel_*` / `MEL_*`.
- Neutralized API concepts:
  - Patch kinds: `MEL_PATCH_MODAL`, `MEL_PATCH_IMPACT`, `MEL_PATCH_FM`,
    `MEL_PATCH_TONE`, `MEL_PATCH_NOISE`, `MEL_PATCH_SAMPLE`,
    `MEL_PATCH_CUSTOM`.
  - Layer roles: `MEL_LAYER_BASS`, `MEL_LAYER_ARP`, `MEL_LAYER_PAD`,
    `MEL_LAYER_PERC`.
  - Controls: `MEL_CONTROL_ENERGY`, `MEL_CONTROL_MOD_1..3`,
    `MEL_CONTROL_MASTER_GAIN`, `MEL_CONTROL_MUSIC_GAIN`.
  - Event flags: `MEL_EVENT_FLAG_DUCK_MUSIC`, `MEL_EVENT_FLAG_HIGH_PRIORITY`,
    `MEL_EVENT_FLAG_MUSIC`, `MEL_EVENT_FLAG_SPATIAL`.
  - Layer field `min_intensity` renamed to `min_energy`.
- Updated README, comments, tests, demo bake tool, and build files for neutral
  general-purpose presentation and the new names.
- Bumped `MEL_ABI_VERSION` to `2`.

### Fixed

- Preserved real-time guarantees: render/process paths remain allocation-free,
  lock-free, I/O-free, logging-free, and bounded.

### Pending / known limitations

- Steam Audio SDK integration is still contract-only; the phonon renderer is
  not implemented or validated.
- Host CPU budgets and real 8 kHz hardware validation remain pending.
- Baked FLAC compression remains an external pipeline step; no built-in codec.

## 0.1.0 - 2026-12-27

Initial baseline release: dependency-free C11 procedural synthesis, sample
playback, adaptive sample-clocked score, stereo effects, bounded event intake,
optional Echeia renderer adapter, optional Steam Audio contract, offline WAV
bake tool, and Zig binding. The package version was aligned to `0.1.0` for this
release.
