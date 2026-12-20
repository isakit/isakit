#!/bin/bash
# Checks a release tarball and a sysroot tarball in an empty directory. The
# executable must depend only on the C library, and on macOS also on the
# system C++ library. The release tarball must not contain a sysroot, the
# sysroot must hold the notices of each specification, and the driver must
# produce a Lean project from each of the AArch64, RISC-V, and x86-64
# specifications in the sysroot tarball. The projects are built when Lake is
# available.
#
# Usage: dist/smoke-test.sh TARBALL SYSROOT_TARBALL

set -euo pipefail

if [ $# -ne 2 ]; then
    echo "usage: $0 TARBALL SYSROOT_TARBALL" >&2
    exit 1
fi
tarball=$(realpath "$1")
sysroot_tarball=$(realpath "$2")
dir=$(cd "$(mktemp -d)" && pwd -P)
trap 'rm -rf "$dir"' EXIT
cd "$dir"
tar -xJf "$tarball"
root=$dir/$(basename "$tarball" .tar.xz)
isakit=$root/bin/isakit

if [ "$(uname -s)" = Darwin ]; then
    if otool -L "$isakit" | tail -n +2 |
        grep -v -E '/usr/lib/lib(System\.B|c\+\+\.1)\.dylib'; then
        echo "error: isakit depends on libraries other than the system" \
            "libraries" >&2
        exit 1
    fi
elif ldd "$isakit" | grep -v -E 'linux-vdso|ld-linux|lib(c|m|pthread|dl|rt)\.so'; then
    echo "error: isakit depends on libraries other than the C library" >&2
    exit 1
fi

test "$("$isakit" --print-resource-dir)" = "$root/share/isakit"
test "$("$isakit" --print-sysroot)" = "$root/share/isakit/sysroot"
if [ -e "$root/share/isakit/sysroot" ]; then
    echo "error: the release tarball contains a sysroot" >&2
    exit 1
fi

tar -xJf "$sysroot_tarball"
sysroot=$dir/$(basename "$sysroot_tarball" .tar.xz)
for arch in aarch64 riscv64 x86_64; do
    if [ -z "$(ls -A "$sysroot/$arch/notices" 2>/dev/null)" ]; then
        echo "error: the sysroot has no notices for $arch" >&2
        exit 1
    fi
done
"$isakit" --sysroot="$sysroot" --target=aarch64 --asm='add x3, x2, #5' > /dev/null
"$isakit" --sysroot="$sysroot" --target=riscv64 --asm='addi a0, a1, 5' > /dev/null
"$isakit" --sysroot="$sysroot" --target=x86_64 --asm='add rax, rbx' > /dev/null
"$isakit" --sysroot="$sysroot" --target=aarch64 \
    --config="$sysroot/aarch64/configs/integer.yaml" \
    --namespace=A64 --lean-tests=10 --lean-project=a64 -v
"$isakit" --sysroot="$sysroot" --target=riscv64 \
    --config="$sysroot/riscv64/configs/addi.yaml" \
    --namespace=RV --lean-tests=10 --lean-project=rv -v
"$isakit" --sysroot="$sysroot" --target=x86_64 \
    --config="$sysroot/x86_64/configs/add.yaml" \
    --namespace=X64 --lean-tests=10 --lean-project=x64 -v
if command -v lake > /dev/null; then
    (cd a64 && lake build)
    (cd rv && lake build)
    (cd x64 && lake build)
else
    echo "lake is not installed, the Lean projects are not built"
fi
