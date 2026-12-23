#!/bin/bash
# Builds the default sysroot without building isakit. The setup step runs
# setup-aslref.sh, setup-sail.sh, and setup-intel.sh for the architectures of
# ARCHS, which check out the specifications and their frontends at pinned
# commits and write the serialized specifications, their encoding trees, and
# their notices to external. The assemble step copies those files and the
# configurations of spec into a sysroot with the layout and names of
# share/isakit/sysroot in an installation, replacing the directory of each
# architecture of ARCHS in it. isakit
# finds the sysroot at share/isakit/sysroot of its installation, or with
# --sysroot or ISAKIT_SYSROOT.
#
# Usage: dist/sysroot.sh DIR [STEP...]
#
# STEP is setup or assemble, and both run when none is given.
#
# Environment:
#   ARCHS           architectures of the sysroot, a list of aarch64, riscv64,
#                   riscv32, and x86_64, all of them by default
#   ISAKIT_AARCH64_AST, ISAKIT_AARCH64_ENCODINGS, ISAKIT_AARCH64_NOTICES,
#   ISAKIT_RISCV64_AST, ISAKIT_RISCV64_ENCODINGS, ISAKIT_RISCV64_NOTICES,
#   ISAKIT_RISCV32_ENCODINGS,
#   ISAKIT_X86_64_AST, ISAKIT_X86_64_ENCODINGS, ISAKIT_X86_64_NOTICES
#                   files and notice directories that the assemble step
#                   copies, the outputs of the setup scripts in external by
#                   default
#
# setup-aslref.sh builds aslref in the current opam environment, which needs
# dune, menhir, zarith, msgpck, and logs. The other setup scripts create opam
# switches of their own.

set -euo pipefail

SOURCE_DIR=$(cd "$(dirname "$0")/.." && pwd)
ISAKIT_AARCH64_AST=${ISAKIT_AARCH64_AST:-$SOURCE_DIR/external/aarch64.msgpack}
ISAKIT_AARCH64_ENCODINGS=${ISAKIT_AARCH64_ENCODINGS:-$SOURCE_DIR/external/aarch64-encodings.json}
ISAKIT_RISCV64_AST=${ISAKIT_RISCV64_AST:-$SOURCE_DIR/external/sail-riscv.msgpack}
ISAKIT_RISCV64_ENCODINGS=${ISAKIT_RISCV64_ENCODINGS:-$SOURCE_DIR/external/sail-riscv-encodings.json}
ISAKIT_RISCV32_ENCODINGS=${ISAKIT_RISCV32_ENCODINGS:-$SOURCE_DIR/external/sail-riscv32-encodings.json}
ISAKIT_X86_64_AST=${ISAKIT_X86_64_AST:-$SOURCE_DIR/external/x86_64.msgpack}
ISAKIT_X86_64_ENCODINGS=${ISAKIT_X86_64_ENCODINGS:-$SOURCE_DIR/external/x86_64-encodings.json}
ISAKIT_AARCH64_NOTICES=${ISAKIT_AARCH64_NOTICES:-$SOURCE_DIR/external/notices/aarch64}
ISAKIT_RISCV64_NOTICES=${ISAKIT_RISCV64_NOTICES:-$SOURCE_DIR/external/notices/riscv64}
ISAKIT_X86_64_NOTICES=${ISAKIT_X86_64_NOTICES:-$SOURCE_DIR/external/notices/x86_64}
ARCHS=${ARCHS:-aarch64 riscv64 riscv32 x86_64}

if [ $# -eq 0 ]; then
    echo "usage: $0 DIR [setup|assemble...]" >&2
    exit 1
fi
DIR=$1
shift
STEPS=("$@")
if [ ${#STEPS[@]} -eq 0 ]; then
    STEPS=(setup assemble)
fi

# Prints the default of a release cache variable of dist/CMakeLists.txt.
release() {
    sed -n "s/^set($1 \"\([^\"]*\)\".*/\1/p" "$SOURCE_DIR/dist/CMakeLists.txt"
}

setup() {
    local arch sail=
    for arch in $ARCHS; do
        case $arch in
        aarch64) "$SOURCE_DIR/setup-aslref.sh" ;;
        riscv64 | riscv32)
            # One run serves both.
            [ -n "$sail" ] || "$SOURCE_DIR/setup-sail.sh"
            sail=1
            ;;
        x86_64) "$SOURCE_DIR/setup-intel.sh" ;;
        *)
            echo "error: unknown architecture $arch" >&2
            exit 1
            ;;
        esac
    done
}

# Installs the specification of an architecture, its encoding tree, its
# notices, and the configurations of a directory of spec into the sysroot.
install_arch() {
    local arch=$1 release=$2 ast=$3 tree=$4 notices=$5 configs=$6
    for file in "$ast" "$tree"; do
        if [ ! -f "$file" ]; then
            echo "error: $file does not exist, run the setup step" >&2
            exit 1
        fi
    done
    if [ -z "$(ls -A "$notices" 2>/dev/null)" ]; then
        echo "error: $notices has no notices, run the setup step" >&2
        exit 1
    fi
    rm -rf "${DIR:?}/$arch"
    mkdir -p "$DIR/$arch/configs" "$DIR/$arch/notices"
    install -m 644 "$ast" "$DIR/$arch/$arch-$release.msgpack"
    install -m 644 "$tree" "$DIR/$arch/$arch-$release-encodings.json"
    install -m 644 "$notices"/* "$DIR/$arch/notices"
    install -m 644 "$SOURCE_DIR/spec/$configs"/*.yaml "$DIR/$arch/configs"
}

assemble() {
    local arch
    for arch in $ARCHS; do
        case $arch in
        aarch64)
            install_arch aarch64 "$(release ISAKIT_AARCH64_RELEASE)" \
                "$ISAKIT_AARCH64_AST" "$ISAKIT_AARCH64_ENCODINGS" \
                "$ISAKIT_AARCH64_NOTICES" aarch64
            ;;
        riscv64)
            install_arch riscv64 "$(release ISAKIT_RISCV64_RELEASE)" \
                "$ISAKIT_RISCV64_AST" "$ISAKIT_RISCV64_ENCODINGS" \
                "$ISAKIT_RISCV64_NOTICES" riscv
            ;;
        riscv32)
            # RV32 has the model of RV64, and its configurations include those of
            # RV64 from the directory above theirs.
            install_arch riscv32 "$(release ISAKIT_RISCV64_RELEASE)" \
                "$ISAKIT_RISCV64_AST" "$ISAKIT_RISCV32_ENCODINGS" \
                "$ISAKIT_RISCV64_NOTICES" riscv/rv32
            install -m 644 "$SOURCE_DIR"/spec/riscv/*.yaml "$DIR/riscv32"
            ;;
        x86_64)
            install_arch x86_64 "$(release ISAKIT_X86_64_RELEASE)" \
                "$ISAKIT_X86_64_AST" "$ISAKIT_X86_64_ENCODINGS" \
                "$ISAKIT_X86_64_NOTICES" x86_64
            ;;
        *)
            echo "error: unknown architecture $arch" >&2
            exit 1
            ;;
        esac
    done
    echo "$DIR"
}

for step in "${STEPS[@]}"; do
    case $step in
    setup) setup ;;
    assemble) assemble ;;
    *)
        echo "error: unknown step $step" >&2
        exit 1
        ;;
    esac
done
