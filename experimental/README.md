# Experimental material

Files under `experimental/` are design notes or unimplemented sketches. They
are not built by CMake or Zig, are not installed, are not included in package
exports, and are outside the API/ABI stability policy in
`docs/STABILITY.md`.

## Steam Audio

`experimental/steam/mel_steam.{h,c}` is an explicitly unimplemented interface
sketch for a future spatial-audio backend. It is not a functional integration,
does not link the Steam Audio SDK, and must not be advertised or installed as
ready. The `.c` file provides stub definitions solely for this sketch; they are
never built or installed. Its `available()` query returns false and its
create/process calls return explanatory failure/unsupported results.

The supported optional integration surface is the Echeia renderer adapter in
`integrations/echeia/`, enabled only when explicitly selected with
`MEL_ENABLE_ECHEIA=ON` and a valid Echeia checkout. Spatial output itself is
provided through the core generic split-bus contract
(`mel_runtime_render_buses()`); any spatializer can consume that contract
without being part of the core or default installation.
