#!/usr/bin/env bash
# The host CI job, run locally: every header through a TU that includes it, every
# test TU with fatal warnings, then a full build and ctest per compiler.
#
# GTEST_SRC (optional) points at a googletest checkout; without it CMake fetches
# its own and the include path for the syntax checks is read from the build tree.
set -euo pipefail
cd "$(dirname "$0")/.."

FLAGS=(-std=c++20 -Wall -Wextra -Wpedantic -Werror)
WORK="$HOME/patick-ci-work"
mkdir -p "$WORK"
fail=0

step() { echo; echo "=== $* ==="; }

step "headers, each through a TU that includes it"
for header in include/patick/*.hpp; do
    name="${header#include/}"
    printf '#include <%s>\n#include <%s>\n' "$name" "$name" > "$WORK/header-check.cpp"
    for compiler in g++ clang++; do
        if "$compiler" "${FLAGS[@]}" -Iinclude -fsyntax-only "$WORK/header-check.cpp"; then
            echo "ok   $compiler $name"
        else
            echo "FAIL $compiler $name"
            fail=1
        fi
    done
done

for header in tools/*.hpp; do
    name="${header#tools/}"
    printf '#include <%s>\n#include <%s>\n' "$name" "$name" > "$WORK/header-check.cpp"
    for compiler in g++ clang++; do
        if "$compiler" "${FLAGS[@]}" -Iinclude -Itools -fsyntax-only "$WORK/header-check.cpp"; then
            echo "ok   $compiler tools/$name"
        else
            echo "FAIL $compiler tools/$name"
            fail=1
        fi
    done
done

for compiler in g++ clang++; do
    case "$compiler" in
        g++) name=gcc ;;
        clang++) name=clang ;;
        *) name="$compiler" ;;
    esac
    build="$HOME/patick-build-$name"
    step "configure, $compiler"
    rm -rf "$build"
    configure=(-S . -B "$build" -G Ninja
        -DCMAKE_BUILD_TYPE=Release
        -DCMAKE_CXX_COMPILER="$compiler"
        -DPATICK_BUILD_TESTS=ON
        -DPATICK_BUILD_TOOLS=ON)
    if [ -n "${GTEST_SRC:-}" ]; then
        configure+=(-DFETCHCONTENT_SOURCE_DIR_GOOGLETEST="$GTEST_SRC")
    fi
    if cmake "${configure[@]}" >/dev/null; then
        echo "ok   configure $compiler"
    else
        echo "FAIL configure $compiler"
        fail=1
        continue
    fi

    if [ -n "${GTEST_SRC:-}" ]; then
        gtest_include="$GTEST_SRC/googletest/include"
    else
        gtest_include="$build/_deps/googletest-src/googletest/include"
    fi
    if [ ! -d "$gtest_include" ]; then
        echo "FAIL no googletest include for $compiler ($gtest_include)"
        fail=1
        continue
    fi

    step "translation units, $compiler, -fsyntax-only"
    for tu in tests/test_main.cpp tests/test_clock.cpp tests/test_protocol.cpp \
              tests/test_stats.cpp tests/test_scope.cpp tests/test_json.cpp \
              tests/test_fingerprint.cpp tests/test_report.cpp tests/test_evaluate.cpp \
              tests/test_cpuinfo.cpp tests/test_verdict_report.cpp tests/test_verdict_rules.cpp \
              tests/test_process.cpp tests/bench_fixture.cpp \
              tools/main.cpp tools/doctor.cpp tools/environment.cpp tools/run.cpp \
              tools/compare.cpp tools/process_linux.cpp tools/env_linux.cpp \
              examples/bench_clock.cpp; do
        if "$compiler" "${FLAGS[@]}" -Iinclude -Itools -isystem "$gtest_include" -fsyntax-only "$tu"; then
            echo "ok   $compiler $tu"
        else
            echo "FAIL $compiler $tu"
            fail=1
        fi
    done

    step "build and ctest, $compiler"
    if cmake --build "$build"; then
        echo "ok   build $compiler"
    else
        echo "FAIL build $compiler"
        fail=1
        continue
    fi
    if ctest --test-dir "$build" --output-on-failure --timeout 600; then
        echo "ok   ctest $compiler"
    else
        echo "FAIL ctest $compiler"
        fail=1
    fi
done

step "result"
if [ "$fail" -ne 0 ]; then
    echo "FAILED"
    exit 1
fi
echo "ALL GREEN"
