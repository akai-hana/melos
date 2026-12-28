#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Installed-package smoke test (POSIX): minimal core static, default shared with
# optional modules/tools/capacity overrides, full static, and optional Echeia.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
WORK=${MEL_CONSUMER_WORK:-$(mktemp -d "${TMPDIR:-/tmp}/melos-consumer.XXXXXX")}
mkdir -p "$WORK"
if [ -z "${MEL_CONSUMER_KEEP:-}" ]; then
    trap 'rm -rf "$WORK"' EXIT HUP INT TERM
else
    echo "consumer work directory: $WORK"
fi

CC_BIN=${CC:-cc}
for tool in cmake "$CC_BIN" pkg-config; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "test_install_consumer: missing required tool: $tool" >&2
        exit 77
    fi
done

CMAKE_COMMON="-DCMAKE_BUILD_TYPE=Release"
CMAKE_STRICT_CFLAGS="-DCMAKE_C_FLAGS=-Wall -Wextra -Wpedantic -Werror"
JOBS=${MEL_CONSUMER_JOBS:-2}

find_library_dir() {
    prefix=$1
    for dir in "$prefix/lib" "$prefix/lib64" "$prefix/lib/x86_64-linux-gnu"; do
        if [ -f "$dir/pkgconfig/melos.pc" ]; then
            printf '%s\n' "$dir"
            return 0
        fi
    done
    pcfile=$(find "$prefix" -type f -name melos.pc -print 2>/dev/null | head -n 1)
    if [ -z "$pcfile" ]; then
        pcfile=$(find "$prefix" -type f -name '*.pc' -print 2>/dev/null | head -n 1)
    fi
    if [ -n "$pcfile" ]; then
        dirname "$(dirname "$pcfile")"
        return 0
    fi
    echo "test_install_consumer: no pkg-config lib directory under $prefix" >&2
    return 1
}

check_no_experimental() {
    prefix=$1
    if find "$prefix" \( -iname '*steam*' -o -name 'mel_steam.h' \) -print | grep -q .; then
        echo "test_install_consumer: experimental Steam artifact installed" >&2
        exit 1
    fi
}

run_consumer_cmake() {
    src=$1 build=$2 prefix=$3 mode=$4 expect_cap=$5 with_echeia=$6
    extra_prefix=${7:-}
    cmake_prefix="$prefix"
    if [ -n "$extra_prefix" ]; then
        cmake_prefix="$prefix;$extra_prefix"
    fi
    cmake -S "$src" -B "$build" \
        "$CMAKE_COMMON" "$CMAKE_STRICT_CFLAGS" \
        -DCMAKE_PREFIX_PATH="$cmake_prefix" \
        -DMEL_CONSUMER_MODE="$mode" \
        -DMEL_CONSUMER_EXPECT_CAPACITY="$expect_cap" \
        -DMEL_CONSUMER_WITH_ECHEIA="$with_echeia"
    cmake --build "$build" -j "$JOBS"
    "$build/consumer"
}

run_consumer_pkgconfig() {
    src=$1 out=$2 prefix=$3 mode=$4 expect_cap=$5 with_echeia=$6
    extra_prefix=${7:-}
    libdir=$(find_library_dir "$prefix")
    pcpath="$libdir/pkgconfig"
    if [ -n "$extra_prefix" ]; then
        extra_libdir=$(find_library_dir "$extra_prefix")
        pcpath="$pcpath:$extra_libdir/pkgconfig"
    fi
    pkg=melos
    if [ "$with_echeia" = ON ]; then
        pkg=mel_echeia
    fi
    pc_mode="--libs"
    if [ -f "$libdir/libmelos.a" ] || [ -f "$libdir/libmelos.lib" ]; then
        pc_mode="--static --libs"
    fi
    cflags=$(PKG_CONFIG_PATH="$pcpath" pkg-config --cflags "$pkg")
    libs=$(PKG_CONFIG_PATH="$pcpath" pkg-config $pc_mode "$pkg")
    defs=""
    if [ "$expect_cap" = ON ]; then
        defs="-DMEL_CONSUMER_EXPECT_CAPACITY=1"
    fi
    if [ "$with_echeia" = ON ]; then
        defs="$defs -DMEL_CONSUMER_WITH_ECHEIA=1"
    fi
    rpath=""
    if [ -f "$libdir/libmelos.so" ] || [ -f "$libdir/libmelos.dylib" ]; then
        rpath="-Wl,-rpath,$libdir"
    fi
    if [ -n "${extra_libdir:-}" ] && { [ -f "$extra_libdir/libmelos.so" ] || [ -f "$extra_libdir/libmelos.dylib" ]; }; then
        rpath="$rpath -Wl,-rpath,$extra_libdir"
    fi
    # shellcheck disable=SC2086
    "$CC_BIN" -std=c11 -Wall -Wextra -Wpedantic -Werror $defs $cflags \
        "$src" $libs $rpath -o "$out"
    "$out"
}

echo "== minimal core static install =="
PREFIX_CORE="$WORK/prefix-core"
cmake -S "$ROOT" -B "$WORK/build-core" \
    "$CMAKE_COMMON" "$CMAKE_STRICT_CFLAGS" \
    -DCMAKE_INSTALL_PREFIX="$PREFIX_CORE" \
    -DBUILD_SHARED_LIBS=OFF \
    -DMEL_ENABLE_SCORE=OFF -DMEL_ENABLE_EFFECTS=OFF \
    -DMEL_BUILD_TESTS=OFF -DMEL_BUILD_EXAMPLES=OFF -DMEL_BUILD_TOOLS=OFF \
    -DMEL_ENABLE_ECHEIA=OFF
cmake --build "$WORK/build-core" -j "$JOBS"
cmake --install "$WORK/build-core"

test -f "$PREFIX_CORE/include/mel.h"
test ! -e "$PREFIX_CORE/include/mel_score.h"
test ! -e "$PREFIX_CORE/include/mel_effects.h"
test ! -e "$PREFIX_CORE/include/mel_echeia.h"
test -f "$PREFIX_CORE/share/man/man3/mel.3"
test ! -e "$PREFIX_CORE/share/man/man3/mel_score.3"
test -f "$PREFIX_CORE/share/doc/melos/README.md"
test -f "$PREFIX_CORE/share/doc/melos/LICENSE"
test -f "$PREFIX_CORE/share/doc/melos/docs/VALIDATION.md"
test -f "$PREFIX_CORE/share/doc/melos/docs/STABILITY.md"
test ! -e "$(find_library_dir "$PREFIX_CORE")/pkgconfig/mel_echeia.pc"
check_no_experimental "$PREFIX_CORE"
if PKG_CONFIG_PATH="$(find_library_dir "$PREFIX_CORE")/pkgconfig" \
    pkg-config --exists melos; then :; else
    echo "test_install_consumer: minimal melos.pc missing" >&2
    exit 1
fi

run_consumer_cmake "$ROOT/tests/consumer" "$WORK/consumer-core-cmake" \
    "$PREFIX_CORE" core OFF OFF
run_consumer_pkgconfig "$ROOT/tests/consumer/consumer_core.c" \
    "$WORK/consumer-core-pc" "$PREFIX_CORE" core OFF OFF

echo "== default shared install (score/effects/tool + capacity overrides) =="
PREFIX_FULL="$WORK/prefix-full"
cmake -S "$ROOT" -B "$WORK/build-full" \
    "$CMAKE_COMMON" "$CMAKE_STRICT_CFLAGS" \
    -DCMAKE_INSTALL_PREFIX="$PREFIX_FULL" \
    -DBUILD_SHARED_LIBS=ON \
    -DMEL_ENABLE_SCORE=ON -DMEL_ENABLE_EFFECTS=ON \
    -DMEL_BUILD_TESTS=OFF -DMEL_BUILD_EXAMPLES=ON -DMEL_BUILD_TOOLS=ON \
    -DMEL_ENABLE_ECHEIA=OFF \
    -DMEL_MAX_VOICES=8 -DMEL_MAX_STEPS=16
cmake --build "$WORK/build-full" -j "$JOBS"
cmake --install "$WORK/build-full"

for header in mel.h mel_score.h mel_effects.h; do
    test -f "$PREFIX_FULL/include/$header"
done
test ! -e "$PREFIX_FULL/include/mel_echeia.h"
test -f "$PREFIX_FULL/share/man/man3/mel.3"
test -f "$PREFIX_FULL/share/man/man3/mel_score.3"
test -f "$PREFIX_FULL/share/man/man3/mel_effects.3"
test -x "$PREFIX_FULL/bin/mel_bake"
test -x "$PREFIX_FULL/bin/mel_bench"
test -f "$PREFIX_FULL/share/doc/melos/docs/VALIDATION.md"
test -f "$PREFIX_FULL/share/doc/melos/docs/STABILITY.md"
check_no_experimental "$PREFIX_FULL"

"$PREFIX_FULL/bin/mel_bake" --out "$WORK/baked.wav" --rate 8000 --seconds 0.1 --seed 7
test -s "$WORK/baked.wav"
if [ "$(head -c 4 "$WORK/baked.wav")" != "RIFF" ]; then
    echo "test_install_consumer: mel_bake output is not RIFF WAV" >&2
    exit 1
fi
"$PREFIX_FULL/bin/mel_bench" --rate 8000 --block 64 --seconds 0.05 --voices 4 \
    --max-cpu-percent 10000 > "$WORK/bench.log"
grep -q "mel_bench core" "$WORK/bench.log"
grep -q "mel_bench effects" "$WORK/bench.log"

run_consumer_cmake "$ROOT/tests/consumer" "$WORK/consumer-full-cmake" \
    "$PREFIX_FULL" full ON OFF
run_consumer_pkgconfig "$ROOT/tests/consumer/consumer_optional.c" \
    "$WORK/consumer-full-pc" "$PREFIX_FULL" full ON OFF

echo "== full static install (score/effects + static pkg-config) =="
PREFIX_STATIC="$WORK/prefix-full-static"
cmake -S "$ROOT" -B "$WORK/build-full-static" \
    "$CMAKE_COMMON" "$CMAKE_STRICT_CFLAGS" \
    -DCMAKE_INSTALL_PREFIX="$PREFIX_STATIC" \
    -DBUILD_SHARED_LIBS=OFF \
    -DMEL_ENABLE_SCORE=ON -DMEL_ENABLE_EFFECTS=ON \
    -DMEL_BUILD_TESTS=OFF -DMEL_BUILD_EXAMPLES=OFF -DMEL_BUILD_TOOLS=OFF \
    -DMEL_ENABLE_ECHEIA=OFF \
    -DMEL_MAX_VOICES=8 -DMEL_MAX_STEPS=16
cmake --build "$WORK/build-full-static" -j "$JOBS"
cmake --install "$WORK/build-full-static"

test -f "$PREFIX_STATIC/include/mel.h"
test -f "$PREFIX_STATIC/include/mel_score.h"
test -f "$PREFIX_STATIC/include/mel_effects.h"
check_no_experimental "$PREFIX_STATIC"
run_consumer_cmake "$ROOT/tests/consumer" "$WORK/consumer-full-static-cmake" \
    "$PREFIX_STATIC" full ON OFF
run_consumer_pkgconfig "$ROOT/tests/consumer/consumer_optional.c" \
    "$WORK/consumer-full-static-pc" "$PREFIX_STATIC" full ON OFF

if [ -z "${ECHEIA_DIR:-}" ]; then
    if [ -n "${MEL_REQUIRE_ECHEIA:-}" ]; then
        echo "test_install_consumer: ECHEIA_DIR is required by MEL_REQUIRE_ECHEIA" >&2
        exit 1
    fi
    echo "== skipping Echeia consumer (set ECHEIA_DIR to enable) =="
else
    echo "== optional Echeia install + external consumer =="
    if [ ! -f "$ECHEIA_DIR/CMakeLists.txt" ]; then
        echo "test_install_consumer: ECHEIA_DIR has no CMakeLists.txt: $ECHEIA_DIR" >&2
        exit 1
    fi
    PREFIX_ECH_DEP="$WORK/prefix-echeia-dep"
    PREFIX_ECH="$WORK/prefix-echeia"
    # Do not force Melos's strict warning policy onto the third-party Echeia
    # dependency; supported Echeia releases may emit compiler-specific warnings.
    cmake -S "$ECHEIA_DIR" -B "$WORK/build-echeia-dep" \
        "$CMAKE_COMMON" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX_ECH_DEP" \
        -DBUILD_SHARED_LIBS=OFF \
        -DECHEIA_BUILD_TESTS=OFF -DECHEIA_BUILD_EXAMPLES=OFF \
        -DECHEIA_ENABLE_PIPEWIRE=OFF -DECHEIA_ENABLE_ALSA=OFF
    cmake --build "$WORK/build-echeia-dep" -j "$JOBS"
    cmake --install "$WORK/build-echeia-dep"

    # The embedded Echeia dependency inherits global C flags, so keep this
    # third-party build non-fatal while still building Melos itself cleanly.
    cmake -S "$ROOT" -B "$WORK/build-echeia-melos" \
        "$CMAKE_COMMON" \
        "-DCMAKE_C_FLAGS=-Wall -Wextra -Wpedantic" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX_ECH" \
        -DBUILD_SHARED_LIBS=OFF \
        -DMEL_ENABLE_SCORE=ON -DMEL_ENABLE_EFFECTS=ON \
        -DMEL_ENABLE_ECHEIA=ON -DMEL_ECHEIA_DIR="$ECHEIA_DIR" \
        -DMEL_BUILD_TESTS=OFF -DMEL_BUILD_EXAMPLES=OFF -DMEL_BUILD_TOOLS=OFF
    cmake --build "$WORK/build-echeia-melos" -j "$JOBS"
    cmake --install "$WORK/build-echeia-melos"

    test -f "$PREFIX_ECH/include/mel_echeia.h"
    test -f "$PREFIX_ECH/share/man/man3/mel_echeia.3"
    check_no_experimental "$PREFIX_ECH"
    test -f "$(find_library_dir "$PREFIX_ECH")/pkgconfig/mel_echeia.pc"

    # Core-only consumers from an Echeia-enabled install must not need the
    # Echeia package prefix, echeia.pc, or find_dependency(echeia).
    run_consumer_cmake "$ROOT/tests/consumer" "$WORK/consumer-ech-core-cmake" \
        "$PREFIX_ECH" core-full-install OFF OFF
    run_consumer_pkgconfig "$ROOT/tests/consumer/consumer_core.c" \
        "$WORK/consumer-ech-core-pc" "$PREFIX_ECH" core-full-install OFF OFF

    run_consumer_cmake "$ROOT/tests/consumer" "$WORK/consumer-ech-cmake" \
        "$PREFIX_ECH" full OFF ON "$PREFIX_ECH_DEP"
    run_consumer_pkgconfig "$ROOT/tests/consumer/consumer_optional.c" \
        "$WORK/consumer-ech-pc" "$PREFIX_ECH" full OFF ON "$PREFIX_ECH_DEP"
fi

echo "test_install_consumer: ok"
