#!/bin/sh
# Builds programs of riscv-tests for the hart of spec/riscv/hart.yaml, and
# runs them on a system simulator.
#
# Usage: riscv-tests.sh build SOURCE DIR CC...
#        riscv-tests.sh run DIR SIMULATOR
#
# The build compiles each program of the suites below into DIR, in the p
# environment, which runs in physical memory, and for the suites of user-level
# instructions also in the v environment, which runs them in user mode under
# Sv39 with a kernel that pages on demand. The breakpoint program is left out,
# since it names a CSR that clang does not know, and so is the pmpaddr
# program, since the hart has no PMP entries. The run prints the programs that
# fail, with their exit status, and a count. JOBS is the number of processes,
# one for each processor by default.

set -e
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN)}
USER_SUITES="rv64ui rv64uc rv64um rv64ua rv64uf rv64ud rv64uzba rv64uzbb rv64uzbs rv64uzcb rv64uzicond"
SYSTEM_SUITES="rv64mi rv64si rv64mzicbo"

case $1 in
build)
    source=$2 dir=$3
    shift 3
    mkdir -p "$dir"
    include=$(dirname "$0")/include
    export source dir include
    export CC="$* --target=riscv64-unknown-elf -march=rv64gc_zba_zbb_zbs_zcb_zicond_zicbom_zicboz_zicbop -mabi=lp64d -mcmodel=medany -static -nostdlib -ffreestanding -fvisibility=hidden -msmall-data-limit=0 -Wno-unused-command-line-argument"
    for suite in $USER_SUITES $SYSTEM_SUITES; do
        for file in "$source/isa/$suite"/*.S; do
            name=$(basename "$file" .S)
            case $name in
            breakpoint | pmpaddr) continue ;;
            esac
            echo "p $suite $name"
            case " $USER_SUITES " in
            *" $suite "*) echo "v $suite $name" ;;
            esac
        done
    done | xargs -P "$JOBS" -L 1 sh -c '
        env=$0 suite=$1 name=$2
        extra=
        if [ $env = v ]; then
            extra="-DENTROPY=0x1234567 -std=gnu99 -O2 -fno-builtin -w -I$include $source/env/v/entry.S $source/env/v/vm.c $source/env/v/string.c"
        fi
        $CC -I$source/env/$env -I$source/isa/macros/scalar -T$source/env/$env/link.ld $extra $source/isa/$suite/$name.S -o $dir/$suite-$env-$name'
    ;;
run)
    dir=$2
    export simulator=$3
    ls "$dir" | sed "s|^|$dir/|" | xargs -P "$JOBS" -n 1 sh -c '
        if output=$($simulator -n 20000000 $0 2>&1); then
            echo "pass"
        else
            echo "FAIL $(basename $0): $(echo "$output" | tail -n 1)"
        fi' | sort | uniq -c | sed "s/^ *1 FAIL/FAIL/"
    ;;
esac
