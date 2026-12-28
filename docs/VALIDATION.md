# Validation and performance scope

This page records what Melos 1.0.0 validates in-repository and how to validate
a host integration on target hardware. It is intentionally explicit about
what has and has not been measured.

## Library validation coverage

| Area | Coverage |
| --- | --- |
| Core build without optional modules | CMake minimal build (`MEL_ENABLE_SCORE=OFF MEL_ENABLE_EFFECTS=OFF`) and `test_neutral_core`; exported headers/libraries exclude disabled modules |
| Core API and lifecycle | `test_mel`: config/error boundaries, typed patches/events, control smoothing/master gain, priority/stealing, mid-block split-slot stealing, timing/pending events, zero-frame drain, pause/reset/stale events, sample playback scaling, custom generators, patch seed mixing, sanitization, post-processing, split buses/stereo output, 8 kHz/48 kHz/192 kHz synthetic rates, deterministic block partitioning |
| Diagnostics/limits | Atomic voice snapshots/levels, `mel_get_limits()`, and `test_limits_override` built with reduced capacities including `MEL_SAMPLE_RATE_MIN/MAX` boundary checks |
| Real-time render rules | `test_no_alloc` wraps malloc/calloc/realloc/free and exercises core plus enabled score/effects render, split render, zero-frame drain, and control updates |
| Optional score | `test_score`: config validation/all-or-nothing attach, generic patterns/rests/A-B bars/callbacks, timing, pause/resume/reset, detach/reconfigure |
| Optional effects | `test_effects`: neutral bypass defaults, enabled stages, tails, ducking request clamping/release paths, maximum-depth chorus at the maximum sample rate, final sanitizer/limiter behavior |
| Optional Echeia adapter | `test_mel_echeia` when built with a matching Echeia checkout, plus installed external-consumer compile/run in the consumer smoke script |
| Packaging/installs | `tests/test_install_consumer.sh`: minimal core static install, default shared install with capacity overrides and tools, full static install with `pkg-config --static`, CMake `find_package`/`mel::` targets and `pkg-config`, installed `mel_bake` WAV output and `mel_bench`, optional Echeia install with separate dependency prefix, core-only consumers from an Echeia-enabled install without an Echeia prefix or `echeia.pc`, `mel_echeia.pc`, no loader-environment masking for installed binaries, and no experimental/Steam artifacts |
| Documentation | `tests/check_docs.py` public-symbol coverage and `mandoc -Tlint -Werror` manpage lint (both registered with CTest when tools are present) |
| Toolchains | Linux GCC strict and macOS Clang strict `-Wall -Wextra -Wpedantic -Werror`, Windows MSVC `/W4 /WX` static and shared tools builds, Clang ASan+UBSan, Zig 0.17.1 static builds/tests; install-consumer coverage on Ubuntu (including pinned Echeia 2.0.0), macOS, and Windows CMake-only shared consumers |

Zig builds are static, use default capacities, and do not install CMake or
pkg-config metadata or run the linker-wrapped `test_no_alloc` test; use CMake
for those packaging and override checks. CI also extracts a clean `git
archive` and runs the CMake and Zig test suites from that source archive.

## CPU benchmark (`mel_bench`)

`mel_bench` is an optional offline tool built with `MEL_BUILD_TOOLS=ON` or Zig
`-Dtools=true`. It creates 32 (or `--voices`) modal voices with the maximum
configured partial count, renders fixed blocks for the requested duration, and
reports process CPU time, CPU percentage of real time, and real-time factor
(`audio_s / cpu_s`). With effects enabled it configures delay, chorus, drive,
compressor, and ducking to active values through the optional effects module.
The final rendered block is checked for finite, in-range samples. It is an
offline CPU-budget measurement, not a device latency or scheduling test.

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DMEL_BUILD_TOOLS=ON
cmake --build build-release
./build-release/mel_bench --rate 48000 --block 64 --seconds 2 --voices 32
./build-release/mel_bench --rate 8000 --block 64 --seconds 2 --voices 32
```

Use `--max-cpu-percent X` to make the tool exit non-zero when either the core
or effects case exceeds the threshold, and `--skip-effects` for core only.

### Reference-host measurements

Measured on 2026-12-28 from a Release CMake build (Clang 23.1.8, `-O3` default
Release flags):

- CPU: AMD Ryzen 9 6900HX (8 cores / 16 threads)
- OS: Linux 7.3.9 x86-64
- Melos: 1.0.0, ABI 3, default capacities (`MEL_MAX_VOICES=64`,
  `MEL_MAX_PARTIALS=4`, `MEL_DEFAULT_BLOCK_FRAMES=64`)
- Scenario: 32 active modal voices x 4 partials, block 64, 2.0 s audio,
  three runs; representative values below.

| Rate | Case | CPU time | CPU % of real time | Real-time factor |
| --- | --- | ---: | ---: | ---: |
| 48000 Hz | core only | 151.5 ms | 7.58% | 13.2x |
| 48000 Hz | core + active effects | 154.9 ms | 7.75% | 12.9x |
| 8000 Hz | core only | 31.4 ms | 1.57% | 63.7x |
| 8000 Hz | core + active effects | 31.7 ms | 1.58% | 63.1x |

These figures are a reference point, not a portable guarantee. CPU time scales
with voice count, partial count, effects configuration, compiler, and target.
CI does not enforce a wall-clock performance threshold because shared runners
are noisy; host applications should measure on their target hardware with the
same block size and voice/effects budget using `--max-cpu-percent`.

## Physical device and host-backend validation

Melos has no audio device backend and never opens hardware, sockets, files, or
OS audio APIs in the core. Consequently the library itself cannot exercise a
physical DAC or device driver. Validating physical 8 kHz/low-rate devices and
device-specific buffer/latency behavior belongs to the host audio backend that
calls Melos.

No physical audio device validation is claimed for 1.0.0. In the build
environment used for this release, no user-accessible audio device (`/dev/snd`)
was available for a playback test, so no hardware latency/xrun claim is made.
The synthetic 8 kHz, 48 kHz, and 192 kHz rate tests validate only the DSP and
event/timing math at those sample rates.

Before shipping a host integration claiming device support, validate the host
backend and Melos together on the target device:

1. Rebuild with the intended `MEL_SAMPLE_RATE_MIN/MAX` and capacities; check
   `mel_get_limits()` matches.
2. Use the target backend's real sample rate (including 8 kHz if claimed) and
   fixed block size; verify `mel_runtime_create()` receives the same rate and
   returns no invalid-config error.
3. Run a stress event/control workload for at least several minutes and check
   for xruns, underruns, dropped events/voices, non-finite/out-of-range output,
   and CPU headroom with `mel_bench --max-cpu-percent` on the same host.
4. Exercise zero-frame drain if the backend uses it, pause/resume, reset/stale
   event handling, and timestamp alignment with the backend clock.
5. Record the hardware, OS/driver, backend buffer settings, compiler, and
   measured CPU/xrun results in the host project's validation notes.

## Reporting discrepancies

If a host measurement contradicts the reference numbers or a documented range,
record the hardware/compiler/block/voice/effects configuration and open an issue
with a minimal reproduction rather than changing documented limits silently.
