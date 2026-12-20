#!/bin/bash
# Builds a release of isakit. The toolchain step runs dist/toolchain.sh, which
# builds LLVM, MLIR, and CIRCT and installs them into a prefix. The isakit step
# builds isakit against that prefix and installs its distribution components
# into a staging directory. The package step archives the staging directory
# without its sysroot as a tarball, and the sysroot that dist/sysroot.sh
# assembles from the same specifications as a second tarball, each with its
# checksum. The sysroot holds specifications under their own licenses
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
#   ISAKIT_AARCH64_AST  serialized AArch64 specification to bundle,
#                   external/aarch64.msgpack by default
#   ISAKIT_AARCH64_ENCODINGS  encoding tree of the AArch64 specification to
#                   bundle, external/aarch64-encodings.json by default
#   ISAKIT_RISCV64_AST  serialized RISC-V specification to bundle,
#                   external/sail-riscv.msgpack by default
#   ISAKIT_RISCV64_ENCODINGS  encoding tree of the RISC-V specification to
#                   bundle, external/sail-riscv-encodings.json by default
#   ISAKIT_X86_64_AST  serialized x86-64 specification to bundle,
#                   external/x86_64.msgpack by default
#   ISAKIT_X86_64_ENCODINGS  encoding tree of the x86-64 specification to
#                   bundle, external/x86_64-encodings.json by default
#   ISAKIT_AARCH64_NOTICES, ISAKIT_RISCV64_NOTICES, ISAKIT_X86_64_NOTICES
#                   directories of the notices of each specification to
#                   bundle, external/notices/ARCH by default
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
if command -v sha256sum > /dev/null; then
    SHA256=(sha256sum)
else
    SHA256=(shasum -a 256)
fi
ISAKIT_AARCH64_AST=${ISAKIT_AARCH64_AST:-$SOURCE_DIR/external/aarch64.msgpack}
ISAKIT_AARCH64_ENCODINGS=${ISAKIT_AARCH64_ENCODINGS:-$SOURCE_DIR/external/aarch64-encodings.json}
ISAKIT_RISCV64_AST=${ISAKIT_RISCV64_AST:-$SOURCE_DIR/external/sail-riscv.msgpack}
ISAKIT_RISCV64_ENCODINGS=${ISAKIT_RISCV64_ENCODINGS:-$SOURCE_DIR/external/sail-riscv-encodings.json}
ISAKIT_X86_64_AST=${ISAKIT_X86_64_AST:-$SOURCE_DIR/external/x86_64.msgpack}
ISAKIT_X86_64_ENCODINGS=${ISAKIT_X86_64_ENCODINGS:-$SOURCE_DIR/external/x86_64-encodings.json}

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
    for file in "$ISAKIT_AARCH64_AST" "$ISAKIT_AARCH64_ENCODINGS"; do
        if [ ! -f "$file" ]; then
            echo "error: $file does not exist, run setup-aslref.sh or set" \
                "ISAKIT_AARCH64_AST and ISAKIT_AARCH64_ENCODINGS" >&2
            exit 1
        fi
    done
    for file in "$ISAKIT_RISCV64_AST" "$ISAKIT_RISCV64_ENCODINGS"; do
        if [ ! -f "$file" ]; then
            echo "error: $file does not exist, run setup-sail.sh or set" \
                "ISAKIT_RISCV64_AST and ISAKIT_RISCV64_ENCODINGS" >&2
            exit 1
        fi
    done
    for file in "$ISAKIT_X86_64_AST" "$ISAKIT_X86_64_ENCODINGS"; do
        if [ ! -f "$file" ]; then
            echo "error: $file does not exist, run setup-intel.sh or set" \
                "ISAKIT_X86_64_AST and ISAKIT_X86_64_ENCODINGS" >&2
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
        -DISAKIT_AARCH64_AST="$ISAKIT_AARCH64_AST" \
        -DISAKIT_AARCH64_ENCODINGS="$ISAKIT_AARCH64_ENCODINGS" \
        -DISAKIT_RISCV64_AST="$ISAKIT_RISCV64_AST" \
        -DISAKIT_RISCV64_ENCODINGS="$ISAKIT_RISCV64_ENCODINGS" \
        -DISAKIT_X86_64_AST="$ISAKIT_X86_64_AST" \
        -DISAKIT_X86_64_ENCODINGS="$ISAKIT_X86_64_ENCODINGS"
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
    rm -rf "$WORK_DIR/sysroot"
    ISAKIT_AARCH64_AST=$ISAKIT_AARCH64_AST \
        ISAKIT_AARCH64_ENCODINGS=$ISAKIT_AARCH64_ENCODINGS \
        ISAKIT_RISCV64_AST=$ISAKIT_RISCV64_AST \
        ISAKIT_RISCV64_ENCODINGS=$ISAKIT_RISCV64_ENCODINGS \
        ISAKIT_X86_64_AST=$ISAKIT_X86_64_AST \
        ISAKIT_X86_64_ENCODINGS=$ISAKIT_X86_64_ENCODINGS \
        ISAKIT_AARCH64_NOTICES=${ISAKIT_AARCH64_NOTICES:-} \
        ISAKIT_RISCV64_NOTICES=${ISAKIT_RISCV64_NOTICES:-} \
        ISAKIT_X86_64_NOTICES=${ISAKIT_X86_64_NOTICES:-} \
        "$SOURCE_DIR/dist/sysroot.sh" "$WORK_DIR/sysroot/$SYSROOT_NAME" \
        assemble > /dev/null
    tar -C "$WORK_DIR/sysroot" -cJf "$WORK_DIR/dist/$SYSROOT_NAME.tar.xz" \
        "$SYSROOT_NAME"
    for archive in "$NAME.tar.xz" "$SYSROOT_NAME.tar.xz"; do
        (cd "$WORK_DIR/dist" && "${SHA256[@]}" "$archive" > "$archive.sha256")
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
