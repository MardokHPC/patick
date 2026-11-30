#!/usr/bin/env bash
# The CI sanitizers job, run locally: ASan + UBSan, Debug, ctest with halt_on_error.
# GTEST_SRC (optional) points at a googletest checkout; otherwise CMake fetches one.
set -euo pipefail
cd "$(dirname "$0")/.."

build="$HOME/patick-build-asan"
configure=(-S . -B "$build" -G Ninja
    -DCMAKE_BUILD_TYPE=Debug
    -DCMAKE_CXX_COMPILER=g++
    -DPATICK_BUILD_TESTS=ON
    -DPATICK_BUILD_TOOLS=ON
    "-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined -fno-omit-frame-pointer"
    -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined)
if [ -n "${GTEST_SRC:-}" ]; then
    configure+=(-DFETCHCONTENT_SOURCE_DIR_GOOGLETEST="$GTEST_SRC")
fi

rm -rf "$build"
echo "=== configure ==="
cmake "${configure[@]}" >/dev/null
echo "=== build ==="
cmake --build "$build"
echo "=== ctest (ASan + UBSan) ==="
ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
    ctest --test-dir "$build" --output-on-failure --timeout 600
echo "=== result ==="
echo "ALL GREEN"
