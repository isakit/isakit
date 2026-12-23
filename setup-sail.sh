#!/bin/sh
# Installs Sail into a dedicated opam switch, builds the isakit Sail plugin,
# checks it on a small test specification, and serializes the RISC-V Sail model
# together with the roots of spec/riscv without a configuration, so that every
# configuration value stays symbolic. It also writes the encoding trees of the
# model for RV64 and RV32 next to the serialized model, and the licence of the
# model to external/notices/riscv64. With the argument tools, it stops after
# checking the plugin.
# Sail requires z3 on the PATH.

set -e
cd "$(dirname "$0")"
ROOT=$(pwd)

SWITCH=isakit-sail
OCAML=ocaml-base-compiler.5.3.0
SAIL_VERSION=0.20.3
SAIL_COMMIT=3df54034910b31a1e00d948ee965b2e9603d68e0
SAIL_RISCV_COMMIT=269b4d9bbf78f8ba125897cd09197a5f185bbf98

mkdir -p external build
cd external

if [ ! -d sail-riscv ]; then
    git clone https://github.com/riscv/sail-riscv
fi
if ! git -C sail-riscv cat-file -e "$SAIL_RISCV_COMMIT^{commit}" 2>/dev/null; then
    git -C sail-riscv fetch -q origin
fi
git -C sail-riscv checkout -q "$SAIL_RISCV_COMMIT"

if ! opam switch list --short | grep -qx "$SWITCH"; then
    opam switch create "$SWITCH" "$OCAML" --no-switch -y
fi
if ! opam exec --switch="$SWITCH" -- sh -c 'command -v z3' >/dev/null; then
    echo "setup-sail.sh: z3 is not on the PATH" >&2
    exit 1
fi
opam pin add --switch="$SWITCH" -y -n \
    "git+https://github.com/rems-project/sail.git#$SAIL_COMMIT"
opam install --switch="$SWITCH" -y sail msgpck.1.7

opam exec --switch="$SWITCH" -- dune build --root "$ROOT/sail-plugin" \
    --build-dir "$ROOT/build/sail-plugin" ./sail_plugin_isakit.cmxs
PLUGIN="$ROOT/build/sail-plugin/default/sail_plugin_isakit.cmxs"

cd "$ROOT/sail-plugin/test"
opam exec --switch="$SWITCH" -- sail -plugin "$PLUGIN" \
    --memo-z3-path "$ROOT/build/sail-plugin/z3-cache" \
    --isakit --isakit-check -o "$ROOT/build/sail-plugin/constructs.msgpack" \
    constructs.sail

if [ "${1-}" = tools ]; then
    exit
fi

cd "$ROOT/external/sail-riscv/model"
opam exec --switch="$SWITCH" -- sail -plugin "$PLUGIN" \
    --require-version "$SAIL_VERSION" \
    --strict-var --strict-bitvector --strict-exponentials \
    --memo-z3-path "$ROOT/external/sail-riscv-z3-cache" \
    --isakit --isakit-check -o "$ROOT/external/sail-riscv.msgpack" \
    --isakit-encodings "$ROOT/external/sail-riscv-encodings.json" \
    --isakit-encodings-xlen 64 \
    --isakit-encodings "$ROOT/external/sail-riscv32-encodings.json" \
    --isakit-encodings-xlen 32 \
    --all-modules riscv.sail_project "$ROOT/spec/riscv/isakit.sail_project"

mkdir -p "$ROOT/external/notices/riscv64"
cp "$ROOT/external/sail-riscv/LICENCE" "$ROOT/external/notices/riscv64/LICENCE"
