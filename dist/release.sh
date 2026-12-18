#!/bin/bash
# Builds a release of isakit. The toolchain step builds LLVM, MLIR, and CIRCT
# from the circt submodule and installs them into a prefix. The isakit step
# builds isakit against that prefix and installs its distribution components
# into a staging directory. The package step archives the staging directory
# without its sysroot as a tarball, and the sysroot as a second tarball, each
# with its checksum. The sysroot holds specifications under their own licenses
# and is distributed only in its own tarball. The version step prints the
# version of the CMake project.
#
# Usage: dist/release.sh STEP...
#
# STEP is toolchain, isakit, package, all, or version.
#
# Environment:
#   WORK_DIR        directory for builds and staging, build/release by default
#   TOOLCHAIN_DIR   install prefix of LLVM, MLIR, and CIRCT,
#                   WORK_DIR/toolchain by default
#   CIRCT_SOURCE_DIR  checkout of CIRCT with its LLVM submodule, circt by
#                   default
#   ISAKIT_AARCH64_AST  serialized AArch64 specification to bundle, required
#                   by the isakit step
#   ISAKIT_AARCH64_ENCODINGS  encoding tree of the AArch64 specification to
#                   bundle
#   ASSERTIONS      ON or OFF, ON by default
#   PLATFORM        name of the platform in the archive name, linux-x86_64 by
#                   default
#   RELEASE         version in the archive names, the version of the CMake
#                   project by default
#   JOBS            number of parallel jobs, the number of processors by
#                   default
#   LINK_FLAGS      linker flags for the isakit executables, which link the
#                   C++ runtime statically by default
#   CC, CXX         compilers, as CMake reads them

set -euo pipefail

SOURCE_DIR=$(cd "$(dirname "$0")/.." && pwd)
WORK_DIR=$(mkdir -p "${WORK_DIR:-$SOURCE_DIR/build/release}" &&
    cd "${WORK_DIR:-$SOURCE_DIR/build/release}" && pwd)
TOOLCHAIN_DIR=${TOOLCHAIN_DIR:-$WORK_DIR/toolchain}
CIRCT_SOURCE_DIR=${CIRCT_SOURCE_DIR:-$SOURCE_DIR/circt}
ASSERTIONS=${ASSERTIONS:-ON}
PLATFORM=${PLATFORM:-linux-x86_64}
JOBS=${JOBS:-$(nproc)}
LINK_FLAGS=${LINK_FLAGS--static-libstdc++ -static-libgcc}

VERSION=$(sed -n 's/^project(isakit VERSION \([0-9.]*\).*/\1/p' \
    "$SOURCE_DIR/CMakeLists.txt")
RELEASE=${RELEASE:-$VERSION}
NAME=isakit-$RELEASE-$PLATFORM
SYSROOT_NAME=isakit-$RELEASE-sysroot
STAGE_DIR=$WORK_DIR/stage/$NAME

common_options=(
    -G Ninja
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_INSTALL_PREFIX="$TOOLCHAIN_DIR"
    -DLLVM_ENABLE_ASSERTIONS="$ASSERTIONS"
)

build_toolchain() {
    if [ ! -f "$CIRCT_SOURCE_DIR/llvm/llvm/CMakeLists.txt" ]; then
        echo "error: $CIRCT_SOURCE_DIR has no LLVM checkout," \
            "run git submodule update --init --recursive" >&2
        exit 1
    fi
    # The toolchain leaves out tools, tests, and optional system libraries,
    # so that it builds quickly and the isakit executables depend only on
    # the C library.
    cmake -S "$CIRCT_SOURCE_DIR/llvm/llvm" -B "$WORK_DIR/llvm" \
        "${common_options[@]}" \
        -DLLVM_ENABLE_PROJECTS=mlir \
        -DLLVM_TARGETS_TO_BUILD=host \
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
}

build_isakit() {
    if [ -z "${ISAKIT_AARCH64_AST:-}" ] || [ ! -f "$ISAKIT_AARCH64_AST" ]; then
        echo "error: set ISAKIT_AARCH64_AST to the serialized AArch64" \
            "specification" >&2
        exit 1
    fi
    rm -rf "$STAGE_DIR"
    cmake -S "$SOURCE_DIR" -B "$WORK_DIR/isakit" \
        -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$STAGE_DIR" \
        -DCMAKE_EXE_LINKER_FLAGS="$LINK_FLAGS" \
        -DMLIR_DIR="$TOOLCHAIN_DIR/lib/cmake/mlir" \
        -DCIRCT_DIR="$TOOLCHAIN_DIR/lib/cmake/circt" \
        -DISAKIT_AARCH64_AST="$ISAKIT_AARCH64_AST" \
        -DISAKIT_AARCH64_ENCODINGS="${ISAKIT_AARCH64_ENCODINGS:-}"
    cmake --build "$WORK_DIR/isakit" --target install-distribution-stripped \
        -j "$JOBS"
}

package() {
    if [ ! -x "$STAGE_DIR/bin/isakit" ]; then
        echo "error: $STAGE_DIR has no isakit, run the isakit step" >&2
        exit 1
    fi
    mkdir -p "$WORK_DIR/dist"
    tar -C "$WORK_DIR/stage" -cJf "$WORK_DIR/dist/$NAME.tar.xz" \
        --exclude="$NAME/share/isakit/sysroot" "$NAME"
    tar -C "$STAGE_DIR/share/isakit" -cJf "$WORK_DIR/dist/$SYSROOT_NAME.tar.xz" \
        --transform "s,^sysroot,$SYSROOT_NAME," sysroot
    for archive in "$NAME.tar.xz" "$SYSROOT_NAME.tar.xz"; do
        (cd "$WORK_DIR/dist" && sha256sum "$archive" > "$archive.sha256")
        echo "$WORK_DIR/dist/$archive"
    done
}

if [ $# -eq 0 ]; then
    echo "usage: $0 toolchain|isakit|package|all|version..." >&2
    exit 1
fi
for step in "$@"; do
    case $step in
    toolchain) build_toolchain ;;
    isakit) build_isakit ;;
    package) package ;;
    all) build_toolchain && build_isakit && package ;;
    version) echo "$VERSION" ;;
    *)
        echo "error: unknown step $step" >&2
        exit 1
        ;;
    esac
done
