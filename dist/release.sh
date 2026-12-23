#!/bin/bash
# Builds a release of isakit. The toolchain step runs dist/toolchain.sh, which
# builds LLVM, MLIR, and CIRCT and installs them into a prefix. The isakit step
# builds isakit against that prefix and installs its distribution components
# into a staging directory. The frontend step runs dist/frontend.sh, which
# assembles isakit-sysroot and the frontends it uses to generate the AArch64
# and x86-64 specifications. The package step adds the frontends to the
# staging directory and archives it without its sysroot as a tarball, and a
# sysroot that dist/sysroot.sh assembles with the RISC-V specification alone
# as a second tarball. The sysroot holds a specification under its own
# license and is distributed only in its own tarball. The AArch64 and x86-64
# specifications are not distributed, since isakit-sysroot generates them
# from the releases of their vendors. The version step prints the version of
# the CMake project.
#
# Usage: dist/release.sh STEP...
#
# STEP is toolchain, isakit, frontend, package, all, or version.
#
# Environment:
#   WORK_DIR        directory for builds and staging, build/release by default
#   TOOLCHAIN_DIR   install prefix of LLVM, MLIR, and CIRCT,
#                   WORK_DIR/toolchain by default
#   FRONTEND_DIR    frontends that dist/frontend.sh assembles,
#                   WORK_DIR/frontend by default
#   ISAKIT_RISCV64_AST  serialized RISC-V specification to bundle,
#                   external/sail-riscv.msgpack by default
#   ISAKIT_RISCV64_ENCODINGS, ISAKIT_RISCV32_ENCODINGS  encoding trees of the
#                   RISC-V specification to bundle, sail-riscv-encodings.json
#                   and sail-riscv32-encodings.json in external by default
#   ISAKIT_RISCV64_NOTICES  directory of the notices of the RISC-V
#                   specification to bundle, external/notices/riscv64 by
#                   default
#   PLATFORM        name of the platform in the archive name, linux or macos
#                   followed by the machine name of the host by default
#   RELEASE         version in the archive names, the version of the CMake
#                   project by default
#   JOBS            number of parallel jobs, the number of processors by
#                   default
#   LINK_FLAGS      linker flags for the isakit executables, which link the
#                   C++ runtime statically by default on Linux
#   CC, CXX         compilers, as CMake reads them
#   MACOSX_DEPLOYMENT_TARGET  oldest macOS release the executables support,
#                   13.0 by default on macOS
#
# The toolchain step also reads the environment of dist/toolchain.sh.

set -euo pipefail

SOURCE_DIR=$(cd "$(dirname "$0")/.." && pwd)
WORK_DIR=$(mkdir -p "${WORK_DIR:-$SOURCE_DIR/build/release}" &&
    cd "${WORK_DIR:-$SOURCE_DIR/build/release}" && pwd)
TOOLCHAIN_DIR=${TOOLCHAIN_DIR:-$WORK_DIR/toolchain}
FRONTEND_DIR=${FRONTEND_DIR:-$WORK_DIR/frontend}
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN)}
if [ "$(uname -s)" = Darwin ]; then
    PLATFORM=${PLATFORM:-macos-$(uname -m)}
    LINK_FLAGS=${LINK_FLAGS-}
    export MACOSX_DEPLOYMENT_TARGET=${MACOSX_DEPLOYMENT_TARGET:-13.0}
    # Keeps the tar of macOS from adding AppleDouble files to the archives.
    export COPYFILE_DISABLE=1
else
    PLATFORM=${PLATFORM:-linux-$(uname -m)}
    LINK_FLAGS=${LINK_FLAGS--static-libstdc++ -static-libgcc}
fi
ISAKIT_RISCV64_AST=${ISAKIT_RISCV64_AST:-$SOURCE_DIR/external/sail-riscv.msgpack}
ISAKIT_RISCV64_ENCODINGS=${ISAKIT_RISCV64_ENCODINGS:-$SOURCE_DIR/external/sail-riscv-encodings.json}
ISAKIT_RISCV32_ENCODINGS=${ISAKIT_RISCV32_ENCODINGS:-$SOURCE_DIR/external/sail-riscv32-encodings.json}

VERSION=$(sed -n 's/^project(isakit VERSION \([0-9.]*\).*/\1/p' \
    "$SOURCE_DIR/CMakeLists.txt")
RELEASE=${RELEASE:-$VERSION}
NAME=isakit-$RELEASE-$PLATFORM
SYSROOT_NAME=isakit-$RELEASE-sysroot
STAGE_DIR=$WORK_DIR/stage/$NAME

build_toolchain() {
    WORK_DIR=$WORK_DIR TOOLCHAIN_DIR=$TOOLCHAIN_DIR JOBS=$JOBS \
        "$SOURCE_DIR/dist/toolchain.sh"
}

build_isakit() {
    for file in "$ISAKIT_RISCV64_AST" "$ISAKIT_RISCV64_ENCODINGS" \
        "$ISAKIT_RISCV32_ENCODINGS"; do
        if [ ! -f "$file" ]; then
            echo "error: $file does not exist, run setup-sail.sh or set" \
                "ISAKIT_RISCV64_AST, ISAKIT_RISCV64_ENCODINGS, and" \
                "ISAKIT_RISCV32_ENCODINGS" >&2
            exit 1
        fi
    done
    rm -rf "$STAGE_DIR"
    cmake -S "$SOURCE_DIR" -B "$WORK_DIR/isakit" \
        -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$STAGE_DIR" \
        -DCMAKE_EXE_LINKER_FLAGS="$LINK_FLAGS" \
        -DMLIR_DIR="$TOOLCHAIN_DIR/lib/cmake/mlir" \
        -DCIRCT_DIR="$TOOLCHAIN_DIR/lib/cmake/circt" \
        -DISAKIT_RISCV64_AST="$ISAKIT_RISCV64_AST" \
        -DISAKIT_RISCV64_ENCODINGS="$ISAKIT_RISCV64_ENCODINGS" \
        -DISAKIT_RISCV32_ENCODINGS="$ISAKIT_RISCV32_ENCODINGS"
    cmake --build "$WORK_DIR/isakit" --target install-distribution-stripped \
        -j "$JOBS"
}

build_frontend() {
    "$SOURCE_DIR/dist/frontend.sh" "$FRONTEND_DIR"
}

package() {
    if [ ! -x "$STAGE_DIR/bin/isakit" ]; then
        echo "error: $STAGE_DIR has no isakit, run the isakit step" >&2
        exit 1
    fi
    if [ ! -x "$FRONTEND_DIR/bin/isakit-sysroot" ]; then
        echo "error: $FRONTEND_DIR has no frontends, run the frontend step" >&2
        exit 1
    fi
    cp -R "$FRONTEND_DIR"/. "$STAGE_DIR"
    mkdir -p "$WORK_DIR/dist"
    tar -C "$WORK_DIR/stage" -cJf "$WORK_DIR/dist/$NAME.tar.xz" \
        --exclude="$NAME/share/isakit/sysroot" "$NAME"
    rm -rf "$WORK_DIR/sysroot"
    ARCHS="riscv64 riscv32" \
        ISAKIT_RISCV64_AST=$ISAKIT_RISCV64_AST \
        ISAKIT_RISCV64_ENCODINGS=$ISAKIT_RISCV64_ENCODINGS \
        ISAKIT_RISCV32_ENCODINGS=$ISAKIT_RISCV32_ENCODINGS \
        ISAKIT_RISCV64_NOTICES=${ISAKIT_RISCV64_NOTICES:-} \
        "$SOURCE_DIR/dist/sysroot.sh" "$WORK_DIR/sysroot/$SYSROOT_NAME" \
        assemble > /dev/null
    tar -C "$WORK_DIR/sysroot" -cJf "$WORK_DIR/dist/$SYSROOT_NAME.tar.xz" \
        "$SYSROOT_NAME"
    for archive in "$NAME.tar.xz" "$SYSROOT_NAME.tar.xz"; do
        echo "$WORK_DIR/dist/$archive"
    done
}

if [ $# -eq 0 ]; then
    echo "usage: $0 toolchain|isakit|frontend|package|all|version..." >&2
    exit 1
fi
for step in "$@"; do
    case $step in
    toolchain) build_toolchain ;;
    isakit) build_isakit ;;
    frontend) build_frontend ;;
    package) package ;;
    all) build_toolchain && build_isakit && build_frontend && package ;;
    version) echo "$VERSION" ;;
    *)
        echo "error: unknown step $step" >&2
        exit 1
        ;;
    esac
done
