#!/bin/bash
# Assembles the frontends of the AArch64 and x86-64 specifications into DIR
# with the layout of an installation, so that a release can generate those
# specifications with isakit-sysroot instead of distributing them. It copies
# aslref and iii-serialize, which setup-aslref.sh and setup-intel.sh build,
# into libexec/isakit together with the shared libraries they need that are
# not part of the system, and the scripts, configurations, and support files
# that generate the specifications into share/isakit/frontend. The files of
# herdtools7 are taken from its committed tree, so that no file downloaded
# from Arm is included. Linux needs patchelf.
#
# Usage: dist/frontend.sh DIR

set -euo pipefail

if [ $# -ne 1 ]; then
    echo "usage: $0 DIR" >&2
    exit 1
fi

SOURCE_DIR=$(cd "$(dirname "$0")/.." && pwd)
DIR=$1
HERDTOOLS7=$SOURCE_DIR/external/herdtools7
ISA_TOOLS=$SOURCE_DIR/external/isa-tools
ASLREF=$HERDTOOLS7/_build/default/asllib/aslref.exe
III_SERIALIZE=$SOURCE_DIR/build/iii-serialize/_build/default/serialize/iii_serialize.exe
LIBEXEC=$DIR/libexec/isakit
FRONTEND=$DIR/share/isakit/frontend

if [ ! -x "$ASLREF" ]; then
    echo "error: $ASLREF does not exist, run setup-aslref.sh tools" >&2
    exit 1
fi
if [ ! -x "$III_SERIALIZE" ]; then
    echo "error: $III_SERIALIZE does not exist, run setup-intel.sh tools" >&2
    exit 1
fi

# Prints the default of a release cache variable of dist/CMakeLists.txt.
release() {
    sed -n "s/^set($1 \"\([^\"]*\)\".*/\1/p" "$SOURCE_DIR/dist/CMakeLists.txt"
}

# Copies the shared libraries of the executables that are not part of the C
# library into LIBEXEC/lib, and makes the executables and the libraries find
# each other there.
bundle_linux() {
    local exe line name path lib
    for exe in "$@"; do
        ldd "$exe" | while read -r line; do
            if [[ $line == *"not found"* ]]; then
                echo "error: $exe needs a library that is not found: $line" >&2
                exit 1
            fi
            if [[ ! $line =~ ^([^ ]+)\ =\>\ (/[^ ]+) ]]; then
                continue
            fi
            name=${BASH_REMATCH[1]}
            path=${BASH_REMATCH[2]}
            case $name in
            ld-linux* | libc.so* | libm.so* | libpthread.so* | libdl.so* | \
                librt.so*) ;;
            *) install -m 644 "$path" "$LIBEXEC/lib/$name" ;;
            esac
        done
        patchelf --set-rpath '$ORIGIN/lib' "$exe"
    done
    for lib in "$LIBEXEC/lib"/*; do
        patchelf --set-rpath '$ORIGIN' "$lib"
    done
}

# Copies the libraries that dyld loads for the executables from outside the
# system into LIBEXEC/lib, refers to them through the run path, and signs the
# modified files.
bundle_macos() {
    local exe path file dep name rpath
    for exe in "$@"; do
        { DYLD_PRINT_LIBRARIES=1 "$exe" --help 2>&1 > /dev/null || true; } |
            sed -n 's/^dyld[^:]*: \(<[^>]*> \)*\(\/.*\)$/\2/p' |
            while read -r path; do
                case $path in
                /usr/lib/* | /System/*) ;;
                *.dylib)
                    install -m 644 "$path" "$LIBEXEC/lib/$(basename "$path")"
                    ;;
                esac
            done
    done
    for file in "$@" "$LIBEXEC/lib"/*; do
        [ -e "$file" ] || continue
        otool -l "$file" |
            awk '$1 == "cmd" {cmd = $2} $1 == "path" && cmd == "LC_RPATH" {print $2}' |
            while read -r rpath; do
                install_name_tool -delete_rpath "$rpath" "$file"
            done
        otool -L "$file" | tail -n +2 | awk '{print $1}' | while read -r dep; do
            name=$(basename "$dep")
            if [ -e "$LIBEXEC/lib/$name" ]; then
                install_name_tool -change "$dep" "@rpath/$name" "$file"
            fi
        done
        if [[ $file == "$LIBEXEC/lib/"* ]]; then
            install_name_tool -id "@rpath/$(basename "$file")" \
                -add_rpath @loader_path "$file"
        else
            install_name_tool -add_rpath @executable_path/lib "$file"
        fi
        codesign --force --sign - "$file"
    done
}

rm -rf "$DIR"
mkdir -p "$DIR/bin" "$LIBEXEC/lib" "$FRONTEND/spec/aarch64" \
    "$FRONTEND/spec/x86_64" "$FRONTEND/asl-pseudocode" \
    "$FRONTEND/isa-tools" "$FRONTEND/licenses"

install -m 755 "$SOURCE_DIR/dist/isakit-sysroot" "$DIR/bin/isakit-sysroot"
install -m 755 "$ASLREF" "$LIBEXEC/aslref"
install -m 755 "$III_SERIALIZE" "$LIBEXEC/iii-serialize"
if [ "$(uname -s)" = Darwin ]; then
    bundle_macos "$LIBEXEC/aslref" "$LIBEXEC/iii-serialize"
else
    bundle_linux "$LIBEXEC/aslref" "$LIBEXEC/iii-serialize"
fi

cd "$SOURCE_DIR"
install -m 644 LICENSE "$FRONTEND/LICENSE"
install -m 644 spec/aarch64/generate.sh spec/aarch64/encodings.py \
    spec/aarch64/sysregs.py spec/aarch64/isakit.asl \
    spec/aarch64/shared_pseudocode.patch spec/aarch64/*.yaml \
    "$FRONTEND/spec/aarch64"
install -m 644 spec/x86_64/generate.sh spec/x86_64/serialize.sh \
    spec/x86_64/extract.py spec/x86_64/decoder.py spec/x86_64/encodings.py \
    spec/x86_64/sdm.patch spec/x86_64/*.yaml "$FRONTEND/spec/x86_64"
cp -R spec/x86_64/supplement "$FRONTEND/spec/x86_64/supplement"
git -C "$HERDTOOLS7" archive --format=tar HEAD:herd/libdir/asl-pseudocode |
    tar -x -C "$FRONTEND/asl-pseudocode"
install -m 644 "$ISA_TOOLS/stdlib.isa" "$FRONTEND/isa-tools/stdlib.isa"
install -m 644 "$HERDTOOLS7/LICENSE.txt" "$FRONTEND/licenses/herdtools7-LICENSE.txt"
install -m 644 "$ISA_TOOLS/LICENSE" "$FRONTEND/licenses/isa-tools-LICENSE"

cat > "$FRONTEND/manifest" << EOF
AARCH64_RELEASE=$(release ISAKIT_AARCH64_RELEASE)
X86_64_RELEASE=$(release ISAKIT_X86_64_RELEASE)
SDM_COMMIT=$(sed -n 's/^SDM_COMMIT=//p' setup-intel.sh)
EOF
echo "$DIR"
