> **HISTORICAL / SUPERSEDED:** This is the pre-1.0 planning document retained
> for design history. It describes the 0.2.0 baseline and is not part of the
> current 1.0.0 API, stability, validation, or release contract. See
> `README.md`, `docs/STABILITY.md`, and `docs/VALIDATION.md` for the shipped
> policy and validation scope.

# Melos standalone polish plan

## Status and goal

Baseline: Melos 0.2.0 (`MEL_ABI_VERSION` 2). The core is genuinely dependency-free,
has strong real-time discipline with allocation tests, bounded fixed capacities,
deterministic rendering, and clean optional Echeia/Steam integration boundaries. The
remaining work is to make the public library genuinely general-purpose and composable,
remove music/game-specific defaults from the core, fix several API coherence issues,
write the missing reference documentation/manpage, and complete packaging/CI.

Definition of done:

- The core runtime is a neutral procedural synthesis/sample-playback/mixing engine;
  music sequencing, key/scale conventions, ducking presets, and game-SFX assumptions
  live in optional modules or caller data, not mandatory default behavior.
- Patch configuration and event parameters are self-describing and type-safe rather
  than overloaded magic fields.
- One authoritative sample-rate configuration path and one authoritative master-gain
  path exist; lifecycle, diagnostics, and limits match their documentation.
- The runtime/effects/patch system has clear internal boundaries and documented
  extension points; optional score/effect behavior can be disabled or replaced.
- A complete concise manpage exists, README is onboarding, header comments are the
  canonical symbol contract, and none of the installed docs advertise unimplemented
  integrations as ready.
- CMake, Zig, pkg-config/package export, examples, and CI provide a consistent
  standalone consumer story.

Preserve: no external dependencies in core, fixed bounded capacities, deterministic
offline rendering, precise event timing, render-without-allocation guarantees,
safe input clamping, optional adapter source isolation, and honest hardware-validation
status.

## 1. Separate neutral core from music/game-specific behavior

### 1.1 Define the core responsibility boundary

The current `mel_runtime` mixes several concerns: synthesis patches, sample voices,
event intake, score sequencing, role-specific arpeggio generation, music/SFX buses and
ducking, effects chain, and mixing. Draw explicit module boundaries:

1. **Core runtime:** fixed-capacity runtime, patch/sample registration, voice
   allocation/priority/stealing, event queue and timestamps, continuous controls,
   generic stereo mixing, optional spatial dry-bus output, deterministic render.
2. **Synthesis/DSP module:** patch kinds, generator dispatch, sample playback
   resampling, modal/impact/FM/tone/noise algorithms.
3. **Optional score/sequencer module:** step clock, layers/patterns, step callbacks,
   BPM/bars. If retained, it must not hard-code a melody or assume instrument roles
   with magical semantics.
4. **Optional effects/mix module:** delay/chorus, drive, compressor, limiter, ducking.
   The core should support the smallest useful sanitizing master path; heavier
   effects should be configurable/replaceable or separate optional stages.
5. **Integrations:** Echeia renderer adapter, future spatial post module, file baking
   tools. These never appear in core headers or required build targets.

Acceptance criteria:

- A consumer can compile and use the core without the score module, without music
  presets, and without a spatial adapter.
- `src/mel_runtime.c` is decomposed into focused source files whose public/internal
  boundaries match the list above; no single 1,100-line function file mixes all
  responsibilities.
- README/header describe the core as a generic synth/mixer plus optional components,
  not as an inherently music/game engine.

### 1.2 Remove hard-coded music semantics from core public surface

Current public types bake in game/music concepts:

- `MEL_PATCH_IMPACT` with a specific “shimmer + click” description.
- `MEL_LAYER_BASS/ARP/PAD/PERC` and hard-coded 16-note arpeggio plus role-specific
  semitone/octave shifts in `src/mel_runtime.c`.
- `MEL_CONTROL_ENERGY`, `MEL_EVENT_FLAG_DUCK_MUSIC`, `MEL_PATCH_FLAG_MUSIC`.
- Effects config with fixed `music_gain`/`sfx_gain` and compulsory ducking.
- `mel_runtime_render_buses` documented specifically around Steam Audio/spatial
  modules.

Refactor as follows:

- Move music-oriented layering/role semantics and the arpeggio melody out of core. The
  generic sequencer, if kept, exposes caller-provided pattern data or callbacks; no
  built-in 16-note tune.
- Rename patch kinds to neutral synthesis concepts if they describe algorithms
  (`PERCUSSIVE`/`TRANSIENT` instead of game-flavored `IMPACT`, or document them as
  generic synthesis algorithms). Remove hard-coded game-audio defaults from the core
  patch table; preset patches belong in caller/tool/demo code.
- Move `ENERGY`, ducking, and music/SFX gain presets into an optional music/game
  module or make them generic user-defined control maps/buses. Keep generic controls
  and generic mix buses in core; do not reserve one control for “energy” unless it is
  truly a core control (prefer caller-assigned control IDs or generic modulation
  controls).
- Define generic bus routing rather than hard-coded `music_l/r` and `sfx_l/r` splits.
  At minimum, make effects/ducking disabled unless configured and document buses as
  generic stereo groups. If the bus system remains simple, expose named configurable
  buses or document the two default groups neutrally as generic groups.
- Recast `render_buses` as a generic split-output contract for an external
  spatializer/post-processor: dry mono source blocks + stereo non-spatial block. Remove
  Steam-specific wording and reserved-field references to a particular product.
- Keep spatialization itself out of core; the split-bus contract is optional and
  documented neutrally.

### 1.3 Make effects modular/replaceable

The effects chain is currently fixed in `process_music_fx`/`render_impl`.

- Introduce an internal effects-stage abstraction with explicit stage structs/functions
  (delay, chorus, drive, ducking, compressor, limiter) and a configurable chain.
- Provide a small public extension seam if feasible: either compile-time stage/toogle
  options and a documented chain config, or a caller-supplied processing callback that
  receives post-mix stereo frames under the same RT rules. Ensure external callbacks
  are clearly optional and cannot violate the no-allocation contract silently.
- Ensure disabled stages are bypassed with no hidden per-frame music/SFX routing work.
- Keep sanitization/limiter safety always active at final output; custom processing
  cannot produce non-finite/unbounded output.

### 1.4 Clean optional adapter boundaries

- Keep `integrations/echeia/` as-is semantically, but document it as an optional
  separate component with its own build flag and clear installation story.
- Do not ship an installed `mel_steam.h` stub with no library and no behavior. Either
  remove the Steam stub from default build/install entirely until a functional backend
  exists, or move it under a clearly named `experimental/` location excluded from
  default installs and docs. The header should not claim functions that always fail
  without loud experimental labeling.
- If the Steam contract is retained as a design note, keep it out of the main README
  feature list and public API overview; label it unimplemented.
- Align Zig install behavior with CMake: install only headers for targets actually
  built, and do not install adapter headers without the adapter library.

## 2. Fix public API coherence and ergonomics

### 2.1 Remove duplicate sample-rate input

`mel_runtime_config` contains `sample_rate` while `mel_runtime_create` also takes a
`sample_rate` argument. Choose one authoritative field.

Preferred clean pre-1.0 design:

- Keep `sample_rate` in `mel_runtime_config` and make `mel_runtime_create(config, err,
  err_cap)` consume it. Remove the extra argument.
- If signature compatibility must be preserved for 0.2 users, provide a clearly
  documented precedence rule (`create` argument overrides when non-zero) and deprecate
  one path; do not leave two equally valid-looking fields with only a footnote.
- Define valid sample-rate range, default when zero, and error behavior for invalid
  values; test boundaries.

### 2.2 Make master gain authoritative

`mel_runtime_render`/`render_buses` take a `master_gain` argument that is multiplied
with `MEL_CONTROL_MASTER_GAIN`, while config initializes that control.

Choose one model:

- Preferred: master gain is a continuous control (`MEL_CONTROL_MASTER_GAIN`) with
  config/default initialization and smoothing; remove per-call `master_gain` arguments
  from render entry points. If per-call gain is needed for hosts, document it as an
  explicit render-time gain stage separate from the control and test both; but avoid
  two overlapping knobs that multiply unpredictably.
- Clamp/validate consistently in one helper; document whether smoothing applies to
  control only or both.

### 2.3 Fix documented-vs-actual semantics

- **`max_voices`:** currently docs say `1..MEL_MAX_VOICES`, but 0 means default 32 and
  out-of-range values clamp. Define exact semantics in header/manpage and implement one
  policy (prefer reject invalid config or use documented sentinel 0 with explicit
  constant), and test 0, negative, max, above-max.
- **`mel_runtime_current_voice_level`:** reads voice state non-atomically while docs
  imply atomic diagnostics. Make it concurrency-safe (publish an atomic snapshot/ring
  of levels or a documented stats snapshot produced on the render thread) or mark it
  explicitly as quiescent-only with clear thread rule. Prefer an explicit diagnostics
  snapshot API that is safe after render.
- **`mel_get_limits()`:** ensure values match compiled-time macros exactly and doc
  limits per build. Add tests that override capacity macros and verify runtime query.
- **Voice/patch IDs:** validate handle ranges and document exhaustion/reuse
  determinism.
- **Patch/event structs:** replace overloaded `mel_patch` fields where the same field
  means different things by kind (`ratio`, `index`, `brightness`, `partial_count`) with
  per-kind config unions/sub-structs or named constructors plus validation. Replace
  magic `event_params[]` indices with named fields or explicit constructor helpers and
  documented accessors. Preserve alignment/ABI planning in a version bump.
- **Error reporting:** standardize error strings/codes across create/register/post and
  document which failures are recoverable.
- **Pause/reset/event timing:** keep current precise semantics, add explicit tests for
  edge cases and document them in one canonical section.

### 2.4 Versioning and ABI

Given the cleanup changes above, target a deliberate 0.3/1.0 ABI bump rather than
silently breaking 0.2 users. Document:
- `MEL_ABI_VERSION` change and migration notes.
- Which struct fields are stable vs implementation details.
- Build-time capacity overrides effect on ABI and behavior.
- Deprecation policy for renamed symbols/fields.

## 3. Documentation: add the missing manpage and neutral examples

### 3.1 Write `man/mel.3`

There is currently no manpage anywhere in the tree. Create a concise complete
`man/mel.3` (plus separate small pages if optional modules warrant, for example
`mel_score.3`/`mel_echeia.3` or clear sections in one page) covering:

- Core model and ownership: runtime lifetime, single-thread ownership, render thread
  rules, producer/consumer calls, no-allocation guarantee, no locks/file I/O on render.
- Every public type, field range/units, function, return code, and error string.
- Patches/samples/custom generator contract, voice allocation/stealing, priority and
  voice IDs.
- Events, timestamps, pending queue, zero-frame drain, pause/reset semantics.
- Controls, gain semantics, bus/split-output contract.
- Effects chain, sanitization, determinism and block-partition independence.
- Compile-time limits, ABI version, build/install, optional Echeia adapter, and a
  minimal non-music example.
- Build with `mandoc -Tlint` clean and add doc-coverage checks.

### 3.2 Assign header/README/manpage roles

- **`include/mel.h`:** canonical concise per-symbol contract: ranges, units, ownership,
  return codes, thread rules, and failure behavior. Keep comments terse and complete;
  no tutorial prose.
- **`man/mel.3`:** full reference and one minimal example; avoid duplicating entire
  explanations in three places. Header and manpage must agree.
- **`README.md`:** short overview, build/install, minimal quickstart, supported
  optional components and status, links to manpage. Move detailed API/backing workflow
  out into the manpage/tool docs.
- Replace game/music-centric framing and examples with a generic synthesis snippet:
  configure runtime, register a patch, post an event, render blocks in a loop. Show
  how a caller builds music/game behavior on top, not as the core default.
- Keep the bake tool documented separately as a tool/example, not as the main API
  tutorial. Make clear the core has no built-in file codec and assets are decoded by
  the host.

### 3.3 Document neutrality and optionality clearly

- State clearly which APIs are core vs optional score/effects/Echeia/Steam.
- Remove or clearly mark the Steam stub and any unimplemented contract as
  experimental/out-of-tree.
- Document exact real-time rules for custom generators, callbacks, and (if added)
  custom effects stages.
- Keep honest status reporting (hardware validation/CPU budget pending) concise and
  prominent without turning README into a status dump.

## 4. Build, install, and package for standalone consumers

Current packaging is incomplete: no CMake package export, no pkg-config, no shared
option, no example target, no CI, inconsistent installed headers/targets.

Add:

- CMake package config/export and pkg-config file with correct link flags (`-lm` and
  optional dependencies only when enabled).
- Consistent static/shared option with visibility/export handling for public symbols.
- Install only actually built headers/libraries; exclude experimental Steam artifacts
  or install them together with a clearly enabled experimental target.
- Make optional adapters independent build targets/options (`MEL_ENABLE_ECHEIA`,
  `MEL_ENABLE_STEAM` if retained) and ensure enabling an adapter reports a clear
  configure error if its dependency path is missing.
- Add `examples/` with at least:
  1. Minimal generic synthesis + render loop.
  2. Custom patch/generator example.
  3. Optional readme-only or explicit Echeia adapter example if dependency is present.
- Align Zig build with CMake for headers, options, and installable artifacts.
- Build/install tools only when requested; document the bake tool's dependencies.

## 5. Testing and CI expansion

Existing tests are strong (determinism, limits, pause/reset, buses, custom generators,
no-alloc). Add coverage for:

- Neutral core build with score/music presets disabled and effects stages disabled.
- New patch structs/constructors and event parameter validation.
- Sample-rate/master-gain single-path semantics and boundary values.
- `max_voices` behavior, current-voice diagnostics concurrency contract, limits query
  with override macros.
- Effects chain bypass/replacement (if extension seam added) under no-allocation and
  sanitization tests.
- `render_buses` no-alloc/sanitizer coverage; zero-frame drain; pause/reset stale event
  handling; custom generator misuse/error paths.
- Optional Echeia adapter tests built both in-tree and as an external consumer;
  experimental/spatial stubs clearly excluded or tested only when enabled.
- Shared/static install consumer tests, pkg-config/CMake package consumption, Zig
  module/build test.
- Documentation symbol coverage, manpage lint, and strict warning/sanitizer builds.

Add `.github/workflows/ci.yml` (or equivalent CI) running:
- CMake build/test with default and minimal core configurations.
- Tests with sanitizers and `-Werror`/strict warnings.
- Zig build/test.
- Install + consumer smoke test using exported CMake/pkg-config metadata.
- Manpage lint/documentation coverage.

## 6. Delivery order and checklist

### Phase 1 — Decompose core and remove baked-in app semantics

- [ ] Define core/score/effects/integration boundaries in headers and source files.
- [ ] Move hard-coded arpeggio/roles/music ducking/SFX gain defaults out of core;
  make effects/buses/controls generic and opt-in.
- [ ] Remove Steam-specific public phrasing and experimental stub from default
  surfaces; make `render_buses` a neutral optional spatial-post contract.
- [ ] Split `mel_runtime.c` monolithic logic into focused modules with test-preserving
  behavior.

### Phase 2 — API coherence and effects/patch extensibility

- [ ] Choose one sample-rate path and one master-gain path.
- [ ] Replace overloaded patch fields and magic event indices with typed configs/
  constructors; align max_voices, limits, diagnostics, and docs.
- [ ] Add replaceable/configurable effects chain boundary or documented stage gating;
  keep final output sanitization unconditional.
- [ ] Plan ABI/version bump and migration notes for changed structs/functions.

### Phase 3 — Documentation and examples

- [ ] Write concise complete `man/mel.3` (and optional module pages/sections).
- [ ] Add per-symbol header comments and trim README to neutral onboarding/status.
- [ ] Add generic examples; document score/music usage as an optional layer.
- [ ] Add doc coverage/manpage lint checks.

### Phase 4 — Packaging, CI, and verification

- [ ] Add CMake package export, pkg-config, shared/static options, examples, and
  consistent install rules.
- [ ] Align Zig build/install behavior; remove experimental artifacts from default
  installs.
- [ ] Add expanded tests, no-alloc/sanitizer coverage, installed-consumer smoke tests,
  and CI.
- [ ] Final review: a developer can read the core top-to-bottom, use it as a neutral
  synth/mixer without music/game assumptions, and add an optional module or adapter
  without editing core internals.
