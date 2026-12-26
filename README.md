# Melos

Melos is a dependency-free C11 audio core for procedural synthesis, adaptive
sample-clocked score, deterministic DSP, bounded event handling, and
non-spatial stereo mixing. It is designed to sit below a game runtime and,
optionally, behind Echeia's replaceable renderer ABI.

The core has no dependency on Echeia, Steam Audio, Polychroma, raylib, or an OS
audio backend. It has no mandatory codec dependency.

## What the core owns

- Fixed-capacity synthesis voices (`MELOS_MAX_VOICES`, default cap 64) with
  modal, freeze, FM buzz, tone, noise, and pre-decoded sample patches.
- A sample-clocked adaptive score (`bpm`, bars, steps per beat, up to 8 layers
  with intensity gates and step masks).
- Bounded lock-free SPSC event intake (256 entries, 64-event render drain
  budget, 128-entry future/pending table).
- Atomic continuous controls (intensity, hook tension, combat, speed, master
  and music gain).
- Stereo effects chain: chorus/delay, soft drive, ducking, compressor, limiter
  and finite/range-safe output sanitization.
- Split buses for an optional spatial post module: dry mono spatial sources and
  a separate non-spatial stereo bus, with no double spatialization.
- Deterministic offline rendering; the same inputs produce the same output at
  any block partition.

Application-owned gameplay mappings, assets, FLAC/WAV loading, acoustic scene
data, quality presets, and lifecycle integration belong above Melos.

## Real-time rules

`melos_runtime_create()` allocates once on the owner thread. During
`melos_runtime_render()` and `melos_runtime_render_buses()` there is no heap
allocation, lock acquisition, file I/O, logging, JIT, or unbounded work. A
single producer posts events through the bounded queue; continuous controls use
atomic snapshots; the render thread smooths control changes per sample.

`tests/test_no_alloc.c` verifies the render path under linker `--wrap` guards
(CMake test `test_melos_no_alloc` on GNU/Clang UNIX toolchains).

## Timing, lifecycle, and pauses

- Events with `timestamp_ns == 0` apply at offset 0 immediately.
- Non-zero timestamps are mapped against the block's `frame_index`/`anchor_ns`.
  Past events apply at the current block start; far-future events stay in the
  bounded pending table across calls without blocking the mix.
- `frames == 0` with `out == NULL` is an event-drain call: no timeline advance,
  no score advance, but events and lifecycle requests are consumed.
- `melos_runtime_set_paused(rt, 1)` stops score advancement and new music
  triggers while letting tails ring out. Resume continues from the deliberate
  position with no wall-clock or FPS catch-up and drops stale queued events.
- `melos_runtime_reset(rt, seed)` clears voices, pending events, score state,
  effects, and restarts the score deterministically on the next render.
- Voice allocation is deterministic. Higher priority wins; ties prefer the
  oldest/lowest-priority free voice. Music voices are bounded by
  `max_music_voices`; rejections increment `dropped_voices`.

Lifecycles are applied at the next render call. Query `get_stats()` after a
render/event-drain to observe the applied state.

## Optional Echeia adapter (compile-time selectable)

`integrations/echeia/melos_echeia.{h,c}` implements Echeia's `ech_renderer`
ABI. Echeia owns the device/backend, render clock, event queue, block chunking
and final output guard. The adapter owns one Melos runtime:

```c
melos_echeia_adapter adapter = {0};
melos_echeia_config cfg;
melos_echeia_config_default(&cfg);
cfg.configure = my_configure;     /* register patches/score/effects here */
cfg.user = my_state;
adapter.config = cfg;             /* adapter must remain at a stable address */

ech_renderer renderer = melos_echeia_renderer(&adapter);
ech_config ecfg = ech_config_default();
ech *engine = ech_create_with_renderer(&ecfg, &renderer);
if (!engine || !melos_echeia_runtime(&adapter)) {
    /* init failure; configuration callback did not complete */
}
melos_event ev = {0};
ev.type = MELOS_EVENT_PLAY;
ev.patch_id = 1;
melos_echeia_send(engine, &ev);
```

The adapter advertises `caps = 0`, so Echeia rejects legacy PCM-source calls
instead of routing them into Melos. Events use type `MELOS_ECHEIA_EVENT`
(`ECH_RENDER_EVENT_USER_MIN`) with a `melos_event` payload. `process()` does
not allocate or lock; it translates events, calls Melos render (including
zero-frame drains), and reports a render failure so Echeia can latch/silence
safely. `shutdown()` destroys the runtime. The adapter state is caller-owned
and must outlive the engine.

Build the adapter with CMake:

```sh
cmake -S . -B build -DMELOS_ENABLE_ECHEIA=ON \
  -DMELOS_ECHEIA_DIR=/path/to/echeia
cmake --build build
ctest --test-dir build --output-on-failure
```

## Optional Steam Audio module contract (pending SDK validation)

`integrations/steam/melos_steam.{h,c}` defines the optional acoustic post
boundary and acoustic proxy snapshot contract without adding any dependency to
the core. The module takes:

- `stereo_2d`: music/UI/non-spatial stereo bus from
  `melos_runtime_render_buses()`.
- `dry_mono` + `melos_source_block`: dry mono `SPATIAL` voices only.
- An immutable `melos_acoustic_scene_snapshot` with stable material IDs,
  triangle proxy geometry, and explicit flags including
  `MELOS_ACOUSTIC_SCENE_FLAG_OPEN_GROUND_ONLY`.

A future Steam Audio backend owns HRTF, reflections, occlusion and portals for
`dry_mono`, then sums `stereo_2d` once; Echeia's default spatializer is not
applied to the same sources.

**Current status: the Steam Audio SDK is not present in this repository or
build environment, and the phonon backend is not implemented or validated.**
`melos_steam_available()` returns `0`, `melos_steam_create()` returns `NULL`
with an explanatory error, and `melos_steam_process()` returns
`MELOS_ERR_UNSUPPORTED`. The acoustic contract compiles and is tested without
the SDK. `MELOS_ENABLE_STEAM_AUDIO=ON` requires `MELOS_STEAM_AUDIO_DIR` with
`phonon.h`; even when headers are found, real processing remains explicitly
pending. Current gameplay levels are open-ground only; the
`OPEN_GROUND_ONLY` flag documents that this is insufficient for occlusion,
reflections, and portals until real proxy geometry is authored.

## Baked/FLAC and low-tier path

`melos_bake` renders the deterministic demo score offline to stereo WAV
(16-bit PCM by default, `--float` for 32-bit float):

```sh
melos_bake --out baked.wav --rate 48000 --seconds 12 --seed 1
flac --best --keep-foreign-metadata baked.wav   # optional external codec
```

Melos deliberately has no built-in FLAC/MP3/Opus decoder dependency. A game or
asset pipeline can decode baked FLAC/WAV assets outside the render thread into
immutable float buffers and register them as `MELOS_PATCH_SAMPLE` patches.
A low-tier/baked preset can play those samples with score/effects, or skip
synthesis-heavy patches entirely; procedural synthesis is not mandatory for
baked content. The provided tool writes deterministic WAV using the core
runtime itself; converting to FLAC is an external build step.

## Build and test

CMake (C11 core, tools, tests):

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Zig 0.17+ (static C library, Zig binding, C tests, module contract tests):

```sh
zig build test
zig build
```

The Zig binding is `bindings/melos.zig`; the module name is `melos`.

## CPU budgets and validation status

- Core render work is bounded by `max_voices` (<= 64), fixed partials (<= 4),
  bounded queue/pending tables, and one effects pass per frame. No per-frame
  allocations or unbounded loops are performed.
- Automated tests cover determinism across block partitions, rate stability at
  8 kHz/48 kHz/192 kHz, event queue/pending limits, priority stealing, pause/
  reset lifecycles, split buses, and no allocation in the render path.
- **Host CPU budget measurements and real 8 kHz hardware validation are still
  pending.** The core is rate-configurable down to 8000 Hz and tested at 8000
  Hz synthetically, but no physical 8 kHz device/backend has been exercised.
  Do not treat synthetic unit coverage as a hardware latency/CPU guarantee.
  Measure on target hardware with a fixed-block offline or device loop before
  selecting production voice/effects budgets.

## License

MPL-2.0. See `LICENSE`.
