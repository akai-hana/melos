# Changelog

All notable changes to Melos are documented here. The project follows semantic
versioning; the public C ABI is versioned with `MEL_ABI_VERSION`.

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
