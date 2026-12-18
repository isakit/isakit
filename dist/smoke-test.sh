#!/bin/bash
# Checks a release tarball in an empty directory. The executable must depend
# only on the C library, and the installed driver must produce a Lean project
# from the AArch64 specification and configuration in the default sysroot. The
# project is built when Lake is available. Given the sysroot tarball as well,
# the driver must produce the same model from it with --sysroot.
#
# Usage: dist/smoke-test.sh TARBALL [SYSROOT_TARBALL]

set -euo pipefail

tarball=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
cd "$dir"
tar -xJf "$tarball"
root=$dir/$(basename "$tarball" .tar.xz)
isakit=$root/bin/isakit

if ldd "$isakit" | grep -v -E 'linux-vdso|ld-linux|lib(c|m|pthread|dl|rt)\.so'; then
    echo "error: isakit depends on libraries other than the C library" >&2
    exit 1
fi

test "$("$isakit" --print-resource-dir)" = "$root/share/isakit"
sysroot=$("$isakit" --print-sysroot)
test "$sysroot" = "$root/share/isakit/sysroot"
"$isakit" --target=aarch64 \
    --config="$sysroot/aarch64/configs/integer.yaml" \
    --namespace=A64 --lean-tests=10 --lean-project=a64 -v
if command -v lake > /dev/null; then
    (cd a64 && lake build)
else
    echo "lake is not installed, the Lean project is not built"
fi

if [ $# -ge 2 ]; then
    sysroot_tarball=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
    tar -xJf "$sysroot_tarball"
    separate=$dir/$(basename "$sysroot_tarball" .tar.xz)
    "$isakit" --sysroot="$separate" --target=aarch64 \
        --config="$separate/aarch64/configs/integer.yaml" \
        --namespace=A64 --lean-tests=10 -o separate.lean
    diff a64/A64.lean separate.lean
fi
