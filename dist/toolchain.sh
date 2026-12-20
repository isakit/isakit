#!/bin/bash
# Builds LLVM, MLIR, and CIRCT from the circt submodule and installs them into
# a prefix that dist/release.sh builds isakit against. The continuous
# integration caches the installation by the CIRCT revision and this script.
#
# Usage: dist/toolchain.sh
#
# Environment:
#   WORK_DIR        directory for builds, build/release by default
#   TOOLCHAIN_DIR   install prefix, WORK_DIR/toolchain by default
#   CIRCT_SOURCE_DIR  checkout of CIRCT with its LLVM submodule, circt by
#                   default
#   ASSERTIONS      ON or OFF, ON by default
#   JOBS            number of parallel jobs, the number of processors by
#                   default
#   CC, CXX         compilers, as CMake reads them
#   MACOSX_DEPLOYMENT_TARGET  oldest macOS release the toolchain supports,
#                   13.0 by default on macOS

set -euo pipefail

SOURCE_DIR=$(cd "$(dirname "$0")/.." && pwd)
WORK_DIR=$(mkdir -p "${WORK_DIR:-$SOURCE_DIR/build/release}" &&
    cd "${WORK_DIR:-$SOURCE_DIR/build/release}" && pwd)
TOOLCHAIN_DIR=${TOOLCHAIN_DIR:-$WORK_DIR/toolchain}
CIRCT_SOURCE_DIR=${CIRCT_SOURCE_DIR:-$SOURCE_DIR/circt}
ASSERTIONS=${ASSERTIONS:-ON}
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN)}
if [ "$(uname -s)" = Darwin ]; then
    export MACOSX_DEPLOYMENT_TARGET=${MACOSX_DEPLOYMENT_TARGET:-13.0}
fi

common_options=(
    -G Ninja
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_INSTALL_PREFIX="$TOOLCHAIN_DIR"
    -DLLVM_ENABLE_ASSERTIONS="$ASSERTIONS"
)

if [ ! -f "$CIRCT_SOURCE_DIR/llvm/llvm/CMakeLists.txt" ]; then
    echo "error: $CIRCT_SOURCE_DIR has no LLVM checkout," \
        "run git submodule update --init --recursive" >&2
    exit 1
fi

# The toolchain leaves out tools, tests, and optional system libraries, so
# that it builds quickly and the isakit executables depend only on the C
# library. The targets are those whose assemblers isakit uses for --asm.
cmake -S "$CIRCT_SOURCE_DIR/llvm/llvm" -B "$WORK_DIR/llvm" \
    "${common_options[@]}" \
    -DLLVM_ENABLE_PROJECTS=mlir \
    "-DLLVM_TARGETS_TO_BUILD=AArch64;RISCV;X86" \
    -DLLVM_BUILD_TOOLS=OFF \
    -DLLVM_INSTALL_UTILS=ON \
    -DLLVM_INCLUDE_TESTS=OFF \
    -DLLVM_INCLUDE_BENCHMARKS=OFF \
    -DLLVM_INCLUDE_EXAMPLES=OFF \
    -DLLVM_INCLUDE_DOCS=OFF \
    -DMLIR_INCLUDE_TESTS=OFF \
    -DLLVM_ENABLE_ZLIB=OFF \
    -DLLVM_ENABLE_ZSTD=OFF \
    -DLLVM_ENABLE_LZMA=OFF \
    -DLLVM_ENABLE_LIBXML2=OFF \
    -DLLVM_ENABLE_LIBEDIT=OFF \
    -DLLVM_ENABLE_LIBPFM=OFF
cmake --build "$WORK_DIR/llvm" --target install -j "$JOBS"

cmake -S "$CIRCT_SOURCE_DIR" -B "$WORK_DIR/circt" \
    "${common_options[@]}" \
    -DMLIR_DIR="$TOOLCHAIN_DIR/lib/cmake/mlir" \
    -DLLVM_DIR="$TOOLCHAIN_DIR/lib/cmake/llvm" \
    -DCIRCT_INCLUDE_TOOLS=OFF \
    -DCIRCT_INCLUDE_TESTS=OFF \
    -DCIRCT_INCLUDE_DOCS=OFF
cmake --build "$WORK_DIR/circt" --target install -j "$JOBS"
