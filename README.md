# Melos

Melos is a dependency-free C11 audio runtime for procedural synthesis, sample
playback, bounded event and control intake, deterministic stereo mixing, and
optional sequencing, effects, and Echeia transport integration. It is a neutral
library with no host-application, game-engine, music-theory, OS audio backend,
or mandatory codec dependency.

**Release status:** version 1.0.1, core ABI version 3 (`MEL_ABI_VERSION`).
This release establishes the stable 1.x public API and ABI 3 baseline; see
[`docs/STABILITY.md`](docs/STABILITY.md). The core builds and runs without any
optional module or adapter. Reference-host CPU results and the exact
validation scope are documented in
[`docs/VALIDATION.md`](docs/VALIDATION.md).

## Public surfaces and optional components

The core public header is `include/mel.h` and its library is `melos`.
Everything else is optional and is built, installed, and documented only when
selected:

| Component | Header | Library / target | CMake option |
| --- | --- | --- | --- |
| Core | `mel.h` | `melos` / `mel::melos` | always |
| Generic score | `mel_score.h` | `mel_score` / `mel::mel_score` | `MEL_ENABLE_SCORE` |
| Post-mix effects | `mel_effects.h` | `mel_effects` / `mel::mel_effects` | `MEL_ENABLE_EFFECTS` |
| Echeia adapter | `mel_echeia.h` | `mel_echeia` / `mel::mel_echeia` | `MEL_ENABLE_ECHEIA` |

- **Core** owns fixed-capacity synthesis voices, caller-owned sample playback,
  host custom generators, per-kind typed patch parameters, named event fields,
  a bounded SPSC event queue with timestamped pending events, continuous
  controls (master gain plus caller-defined slots), generic stereo buses,
  dry-spatial/stereo split rendering, and atomic diagnostics. Final
  sanitization and limiting are always active on the stereo output.
- **Score** is a generic, data-driven step sequencer. It contains no built-in
  melody, instrument roles, or presets; callers supply patterns and optional
  step callbacks. See `man/mel_score.3`.
- **Effects** is an opt-in post-mix module whose defaults are completely
  bypassed. It installs through the core post-process seam; the core final
  sanitizer and limiter remain authoritative. See `man/mel_effects.3`.
- **Echeia** is an optional external renderer adapter. It requires an Echeia
  checkout and is not part of the core dependency graph. See `man/mel_echeia.3`.
- **Steam Audio** is not a shipping integration. A clearly marked,
  unimplemented design sketch lives under `experimental/steam/`; it is not
  built, installed, or advertised as working.

The installed reference pages are `mel(3)`, `mel_score(3)`, `mel_effects(3)`,
and `mel_echeia(3)`.

## Minimal C example

`examples/minimal_synth.c` is the complete runnable core-only example:

```c
#include "mel.h"

mel_runtime_config cfg;
mel_runtime_config_default(&cfg);
cfg.sample_rate = 48000;
cfg.master_gain = 0.8f;

char err[128];
mel_runtime *rt = mel_runtime_create(&cfg, err, sizeof(err));
if (!rt) { /* err contains the reason */ }

mel_patch tone;
mel_patch_init(&tone, 1, MEL_PATCH_TONE);
tone.base_freq = 220.0f;
tone.duration_s = 0.25f;
tone.gain = 0.3f;
mel_runtime_register_patch(rt, &tone);

mel_event ev;
mel_event_init(&ev, 1);            /* immediate play, velocity/pitch 1 */
mel_runtime_post_event(rt, &ev);

float block[MEL_DEFAULT_BLOCK_FRAMES * 2];
mel_runtime_render(rt, block, MEL_DEFAULT_BLOCK_FRAMES, 0, 0);
/* consume interleaved stereo block; advance frame_index and anchor_ns */
mel_runtime_destroy(rt);
```

Setup and creation may allocate. Render calls must not allocate, lock, perform
I/O, log, or block. Custom generators and post-process callbacks run on the
render thread and must follow the same rules. The core sanitizes and clamps
the final stereo output even after a caller post-processor.

## Build, test, and install

CMake 3.16+ with a C11 compiler builds the core, default optional modules
(score and effects), examples, and tests:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build --prefix /path/to/prefix
```

Core-only build without any optional module:

```sh
cmake -S . -B build-core -DMEL_ENABLE_SCORE=OFF -DMEL_ENABLE_EFFECTS=OFF
cmake --build build-core
ctest --test-dir build-core --output-on-failure
```

Common CMake options:

- `BUILD_SHARED_LIBS=ON` builds shared libraries instead of static archives.
- `MEL_ENABLE_SCORE`, `MEL_ENABLE_EFFECTS` select optional modules (default
  `ON`).
- `MEL_BUILD_EXAMPLES`, `MEL_BUILD_TESTS` select examples/tests (default `ON`
  for a top-level project).
- `MEL_BUILD_TOOLS=ON` builds the optional `mel_bake` and `mel_bench` offline
  tools; it requires both score and effects (default `OFF`).
- `MEL_ENABLE_ECHEIA=ON -DMEL_ECHEIA_DIR=/path/to/echeia` builds the optional
  adapter and requires a valid Echeia checkout (default `OFF`).
- `MEL_MAX_VOICES`, `MEL_MAX_PATCHES`, `MEL_MAX_SAMPLES`, `MEL_MAX_PARTIALS`,
  `MEL_MAX_STEPS`, `MEL_MAX_TRACKS`, `MEL_GENERATOR_STATE_SIZE`,
  `MEL_EVENT_QUEUE_CAPACITY`, `MEL_PENDING_EVENTS`, `MEL_DRAIN_BUDGET`,
  `MEL_SAMPLE_RATE_MIN`, `MEL_SAMPLE_RATE_MAX`, and
  `MEL_DEFAULT_BLOCK_FRAMES` override compile-time capacities. Overrides
  change the ABI; library and consumers must use matching definitions. The
  exported CMake targets and `melos.pc` carry the definitions automatically,
  and `mel_get_limits()` reports the linked build's values.

Installation contains only headers, libraries, man pages, docs (`LICENSE`,
`README.md`, `CHANGELOG.md`, `docs/VALIDATION.md`, `docs/STABILITY.md`),
example sources, and (when built) the optional `mel_bake` and `mel_bench`
executables for components that were actually built. It also installs a
relocatable CMake package (`melosConfig.cmake`, targets in the `mel::`
namespace), `melos.pc`, and `mel_echeia.pc` only when the Echeia adapter is
built. `melos.pc` has no Echeia dependency; request Echeia explicitly through
the `echeia` component or the `mel_echeia` pkg-config module.

### Consuming the installed package

CMake:

```cmake
find_package(melos 1.0 CONFIG REQUIRED COMPONENTS core)
target_link_libraries(app PRIVATE mel::melos)

# Optional modules when enabled in the installed package:
# find_package(melos 1.0 CONFIG REQUIRED COMPONENTS core score effects)
# target_link_libraries(app PRIVATE mel::mel_score mel::mel_effects)

# Optional Echeia adapter (also needs Echeia on CMAKE_PREFIX_PATH):
# find_package(melos 1.0 CONFIG REQUIRED COMPONENTS core echeia)
# target_link_libraries(app PRIVATE mel::mel_echeia)
```

pkg-config:

```sh
cc app.c $(pkg-config --cflags --libs melos)

# Link a static installation (adds Libs.private from melos.pc and modules):
cc app.c $(pkg-config --cflags --static --libs melos)

# Optional Echeia adapter (mel_echeia.pc Requires: melos echeia):
cc app.c $(pkg-config --cflags --libs mel_echeia)
```

For static installations pass `--static` to `pkg-config --libs`; shared
installations link with the normal flags. When linking from a shell outside
the installed prefix, an executable may need an rpath or loader path for the
shared library directory, exactly as with any C library.

### Zig

Zig 0.17.1+ builds static C libraries, headers, man pages, docs, examples, and
Zig bindings:

```sh
zig build test
zig build
zig build -Dscore=false -Deffects=false   # core-only
zig build -Dtools=true                    # optional mel_bake and mel_bench tools
```

The Zig modules are `melos`, with optional `melos_score` and `melos_effects`;
the Echeia adapter is currently built through CMake.

Zig builds are intentionally narrower than CMake: they produce static C
libraries and Zig bindings with default compile-time capacities only, do not
install pkg-config or CMake package metadata, expose no capacity-override
build options, and do not have a Zig equivalent of the linker-wrapped
`test_no_alloc` test. Use CMake for shared libraries, capacity overrides,
Echeia, and installed package metadata.

## Tools and codecs

`mel_bake` is an optional offline renderer that writes deterministic stereo
WAV (16-bit PCM by default, 32-bit float with `--float`). Build it explicitly
with CMake `-DMEL_BUILD_TOOLS=ON` or Zig `-Dtools=true`:

```sh
mel_bake --out baked.wav --rate 48000 --seconds 12 --seed 1
```

`mel_bench` measures offline CPU cost for a fixed block/voice/effects budget
and can enforce a budget threshold (`--max-cpu-percent`):

```sh
mel_bench --rate 48000 --block 64 --seconds 2 --voices 32
mel_bench --rate 8000 --block 64 --seconds 2 --voices 32 --max-cpu-percent 25
```

Reference-host measurements (Ryzen 9 6900HX, Release build, 32 max-partial
modal voices, 64-frame blocks: ~7.6% CPU core-only and ~7.8% CPU with active
effects at 48 kHz) and the host validation checklist are in
[`docs/VALIDATION.md`](docs/VALIDATION.md). These are host-specific reference
numbers, not portable guarantees.

Melos has no built-in FLAC/MP3/Opus codec. External tools may compress WAV
output, and hosts may decode assets outside the render thread into immutable
float buffers registered as sample patches. The bake and benchmark tools are
optional consumers of the library, not part of the core API; `mel_bench` also
links the optional effects module.

## Real-time contract

- `mel_runtime_create()` and module setup/configuration may allocate on the
  owner thread.
- During `mel_runtime_render()` and `mel_runtime_render_buses()` there is no
  heap allocation, lock acquisition, file I/O, logging, JIT, or unbounded work.
- One producer posts events through a bounded queue; continuous controls are
  atomic targets smoothed on the render thread. Diagnostics are published as
  atomic snapshots after each rendered block, including zero-frame drains.
- A zero-frame render drains queued events without advancing rendered frames or
  score time. Future/past timestamps, pause/resume, and reset semantics are
  documented in `mel(3)`.
- Voice stealing is deterministic: priority first, then oldest serial.
- The same inputs produce the same output regardless of block partitioning.

## Validation, performance, and stability

Automated coverage includes core configuration boundaries and errors, typed
patch/event validation, sanitization, master-gain/control behavior, priorities,
timing/pending queues, pause/reset and stale-event handling, custom generators,
sample playback, split buses, rate stability at 8 kHz/48 kHz/192 kHz,
deterministic block partitioning, score/effects behavior, limits overrides,
no-allocation render checks, documentation/manpage checks, install-consumer
smoke tests, and optional Echeia adapter tests when an Echeia checkout is
supplied. CI covers Linux GCC strict, macOS Clang strict, Clang ASan+UBSan,
Zig 0.17.1, and Windows MSVC builds; see
[Validation and performance](docs/VALIDATION.md) for the full matrix and
reference-host `mel_bench` results.

Melos itself has no audio backend and makes no physical-device claim. Physical
device/low-rate latency and xrun validation belongs to the host backend and
should follow the checklist in `docs/VALIDATION.md`; measure CPU budgets on
target hardware before choosing production voice/effects settings.

API/ABI compatibility, the released 1.0/ABI 3 stability baseline,
capacity-override rules, and the deprecation/experimental policy are in
[`docs/STABILITY.md`](docs/STABILITY.md).

## License

MPL-2.0. See `LICENSE`.
