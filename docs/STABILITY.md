# API and ABI stability policy

Melos 1.0.2 is the current patch release of the 1.x API and ABI version 3
(`MEL_ABI_VERSION`); 1.0.0 was the first stable release. The public C API
and ABI 3 layout are the released baseline for the 1.x series: no breaking
API or ABI changes are planned within
1.x. Patch and minor releases in the 1.x line must preserve ABI 3 and the
documented behavior; any breaking change requires a new major version and a
new ABI version with migration notes.

## Covered interfaces

The stability commitment applies to the installed headers and libraries that
are enabled in a build:

- Core: `include/mel.h`, library `melos`, target `mel::melos`.
- Optional score: `include/mel_score.h`, library `mel_score`,
  target `mel::mel_score`.
- Optional effects: `include/mel_effects.h`, library `mel_effects`,
  target `mel::mel_effects`.
- Optional Echeia adapter: `integrations/echeia/mel_echeia.h`, library
  `mel_echeia`, target `mel::mel_echeia`. Its Echeia dependency and renderer
  contract are owned by Echeia and must be matched at build/link time.

`experimental/` is outside this policy. It contains design notes and stub-only
sketch definitions (including a `.c` file) that are never built, installed,
or exported; it has no API, ABI, or behavioral promise.

## What is stable

Within ABI version 3:

- Exported function names, parameter types, return types, calling convention,
  and semantics documented in the installed man pages.
- Public struct and enum layouts, field meanings, and enum values; callers may
  allocate public config/info structs as documented.
- Compile-time capacity defaults and the meaning of capacity overrides.
- Documented result codes and the standardized create/configure error strings.
- The render-thread contract: no allocation, locks, I/O, logging, or unbounded
  work during render, and unconditional final stereo sanitization/limiting.

Changing the value of any overridable capacity macro (`MEL_MAX_VOICES`,
`MEL_MAX_PATCHES`, `MEL_MAX_SAMPLES`, `MEL_MAX_PARTIALS`, `MEL_MAX_STEPS`,
`MEL_MAX_TRACKS`, `MEL_GENERATOR_STATE_SIZE`, `MEL_EVENT_QUEUE_CAPACITY`,
`MEL_PENDING_EVENTS`, `MEL_DRAIN_BUDGET`, `MEL_SAMPLE_RATE_MIN`,
`MEL_SAMPLE_RATE_MAX`, `MEL_DEFAULT_BLOCK_FRAMES`) changes public struct
sizes or limits and is therefore an ABI-affecting build choice. Library and
consumers must be compiled with matching overrides; the exported CMake targets
and `melos.pc` propagate configured overrides, and `mel_get_limits()` reports
the linked library's values. Zig builds use the default capacities only; use
CMake for capacity-override builds.

## Additions and changes

The following are allowed without incrementing `MEL_ABI_VERSION`:

- New functions, typedefs, or constants that do not change existing layouts or
  values.
- New optional modules, examples, tools, documentation, or adapters.
- Clarifying header/man comments and error diagnostics without changing the
  documented failure class or standardized message.
- Internal source or optimization changes that preserve observable behavior,
  determinism, and real-time rules.

The following require a new major release and an ABI version bump with a
matching release note/migration entry:

- Removing or renaming an exported symbol, enum value, or public field.
- Changing a parameter/return type, struct layout/alignment, constant value, or
  documented default semantic.
- Changing capacity-dependent layouts or defaults.

## Deprecation policy

There are no deprecated public symbols in 1.0.0. If a future 1.x release
replaces an API without changing ABI, the old symbol remains available and
documented in the 1.x line; removal requires a new major version and ABI
version bump. New code must use the installed headers and `mel(3)` pages as
the canonical contract; `PLAN.md` is a historical planning document and is not
part of the release API, and historical changelog entries describe older
releases rather than the current contract.

## Shared-library versioning

CMake shared builds set the library file version to the Melos release version
and the shared-library ABI/SOVERSION to `MEL_ABI_VERSION`. Consumers that load
shared libraries dynamically must check `MEL_ABI_VERSION` (compile time) or the
library file ABI version. `mel_get_limits()` also reports `abi_version`.

## Release checklist

Before tagging a release:

1. Confirm version metadata is consistent across `include/mel.h`
   (`MEL_VERSION_MAJOR/MINOR/PATCH/STRING`), `build.zig.zon`, `README.md`,
   `CHANGELOG.md`, `docs/VALIDATION.md`, `docs/STABILITY.md`, the installed
   man pages (`.Dd` and `.Os Melos <version>` and the `mel.3` version text),
   `tests/mel_zig_test.zig`, the consumer tests, and `find_package(melos ...)`
   examples. Confirm `MEL_ABI_VERSION` and shared-library SOVERSION remain
   `3` for the 1.x line, and bump them only for a major release.
2. Verify `experimental/` remains excluded from builds, installs, and bindings.
3. Re-run default/minimal CMake builds (strict warnings, GCC and Clang),
   sanitizers, Zig build/test/install, the Echeia adapter when available, and
   installed consumers via `sh tests/test_install_consumer.sh` (set
   `ECHEIA_DIR` and `MEL_REQUIRE_ECHEIA=1` for the Echeia matrix entry). The
   script covers minimal core static, shared and static full installs,
   CMake/pkg-config consumers, core-only consumers without an Echeia prefix,
   and tools.
4. Re-run `tests/check_docs.py` (symbol and version metadata coverage) and
   `mandoc -Tlint -Werror man/*.3`.
5. Re-run `mel_bench` on the reference host and update
   `docs/VALIDATION.md` if performance, toolchain, or supported-platform claims
   change.
6. Confirm install trees contain only built headers/libraries/man pages/docs/
   tools/examples; no `experimental/` or Steam artifact may be installed.
