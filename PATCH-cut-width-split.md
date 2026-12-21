# Split on dynamic widths of cut results

## Summary

Supports cuts whose result width depends on a dynamic integer of few values,
which full-system RISC-V configurations need. With address translation
active, `vmem_read_addr` in sail-riscv splits an access that crosses a page
into two parts whose widths depend on the address, and the result width of
the `mem_read` cut is `8 * width`. Before this change, specializing such a
load failed with "the result of a cut has no static type". With the split,
the copies that the split creates carry results of different widths, and a
second bug made them fail with "merge of values of different types".

## Changes

* `Specializer::cutResultType` (`lib/Specialize/PartialEvaluator.cpp`): when
  no fact on a cut result gives a static type, and the width operand of an
  `ap.bits.assume_width` fact on it is a dynamic integer in the current frame
  with a bounded range of few values (`fewValues`), it sets `splitRequest` to
  that value and returns a null type without reporting an error. A width that
  depends on an `ARBITRARY` integer without a range (`fixed`) is an error, as
  for a cut parameter. The two errors it reports ("a field of the result of a
  cut has no static type", "the result of a cut has no static type") are
  suppressed while a split is requested. The caller in `Specializer::call`
  returns `Step::Split` when the type is null and a split is requested, so
  `runPath` rewinds to the call and splits, as it does for a dynamic cut
  parameter.
* `Specializer::mergePaths`: copies that meet are grouped into clusters, and
  each cluster merges into one path. A copy used to join a cluster when it was
  compatible with the first member alone. Compatibility is not transitive,
  because an unspecified value is compatible with a value of any width, so
  copies with 8-bit and 16-bit values could both join a cluster whose first
  member held an unspecified value, and `mergeCluster` then failed. A copy
  now joins a cluster when it is compatible with the first member, and with
  each other member on the frame values and globals that the first member
  leaves unspecified, at any depth of aggregates. The set of such keys is
  computed lazily, when a cluster with two members is compared with a third
  copy, so clusters of one or two members cost what they did before.
* `hasUnspecified` (new, static in `PartialEvaluator.cpp`): whether a value or
  one of its elements is unspecified. Unspecified values are static, so it
  searches static values and the elements of aggregates, and returns false for
  other kinds without expanding unread inputs.
* `docs/ai/develop/Specialization.md`: the paragraph on splits lists the width
  of a cut result, and states where copies of a split merge.
* `test/SailImport/cuts.sail`, `test/SailImport/Inputs/cuts.yaml`: the root
  `parts` calls a cut `read_bytes : forall 'n, 'n in {1, 2, 4}. int('n) ->
  bits(8 * 'n)` through a function whose other path returns `Err(())` with an
  unspecified payload. The width is chosen by two bits of a register, so a
  cluster holds more than two copies. The test checks that the model has
  `i8`, `i16`, and `i32` cuts and passes `--check 200`. It fails without the
  split ("no static type") and without the merge fix ("merge of values of
  different types").

## Limitations

* The width must already have a value in the current frame when the cut is
  reached. The Sail importer computes it before the call, so this holds for
  Sail. A width computed after the call still fails with "the result of a cut
  has no static type".
* The struct-field branch of `cutResultType` has no test, since the Sail
  importer attaches no width fact to a dynamic-width field of a tuple returned
  by a cut.

## Intended invariants

* A split is only requested where the old code failed, since every fact is
  tried for a static type first. The merge change keeps
  apart copies that the old code merged only when a later member is
  incompatible with the incoming copy on a value the first member leaves
  unspecified. Such merges failed for bitvectors of different widths, but
  `compatible` also rejects pairs that `mergeValuesOf` can merge, such as
  different exception values of one type, so output may change in that case.
  It is unchanged for the three `linux-user` configurations.
* The fitness test against the first member is the old test, including its
  check of the globals of the incoming copy only.
* A copy that joins a cluster is compatible with every member on every live
  value and global, given that compatibility between values without
  unspecified parts behaves as an equivalence on the keys that matter.

## Verification

* `check-isakit`: 158 of 158 pass in the worktree.
* The static IR of `spec/riscv/linux-user.yaml`, `spec/aarch64/linux-user.yaml`,
  and `spec/x86_64/linux-user.yaml` is byte-identical to that of master.
  Specialization time, measured side by side with master: riscv64 62.6 s
  (67.6 s), aarch64 62.1 s (69.6 s), x86_64 359 s (381 s).
* RISC-V roots in supervisor mode with Sv39, with the privilege, `satp`, and
  most of `mstatus` as inputs, the model TLB cut, and `translateAddr` cut: LD,
  SD, LW, and AMOADD.D specialize and pass `--check=200`. LD with translation
  inlined passes `--check=300`.
