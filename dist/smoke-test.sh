#!/bin/bash
# Checks a release tarball in an empty directory. The executable must depend
# only on the C library, and the installed driver must produce a Lean project
# from the bundled Arm specification and configuration. The project is built
# when Lake is available.
#
# Usage: dist/smoke-test.sh TARBALL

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

resources=$("$isakit" --print-resource-dir)
test "$resources" = "$root/share/isakit"
specs=("$resources"/spec/arm-*.msgpack)
"$isakit" --spec="${specs[0]}" \
    --config="$resources/configs/arm/integer.yaml" \
    --namespace=A64 --lean-tests=10 --lean-project=a64 -v
if command -v lake > /dev/null; then
    (cd a64 && lake build)
else
    echo "lake is not installed, the Lean project is not built"
fi
