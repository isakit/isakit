#!/bin/sh
# Checks out riscv-tests, whose programs test/C/riscv-tests.test runs on the
# system-mode simulator of RISC-V, at a pinned commit in external.

set -e
cd "$(dirname "$0")"

RISCV_TESTS_COMMIT=d11abcf43810c3f3abcb3e033d4b7de165cd07e7

mkdir -p external
cd external
if [ ! -d riscv-tests ]; then
    git clone https://github.com/riscv-software-src/riscv-tests
fi
if ! git -C riscv-tests cat-file -e "$RISCV_TESTS_COMMIT^{commit}" 2>/dev/null; then
    git -C riscv-tests fetch -q origin
fi
git -C riscv-tests checkout -q "$RISCV_TESTS_COMMIT"
git -C riscv-tests submodule update --init --quiet
