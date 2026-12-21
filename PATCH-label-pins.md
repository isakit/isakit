# Pin enumerations to several labels

## Summary

Adds a form of pinned value that restricts an enumeration global to a set of
labels, written as `'User | Supervisor | Machine'`. The global stays an input,
but reads of it hold one of the labels, so comparisons with the other labels
fold. This is the enumeration analog of a bitvector pinned with `x` bits.

RISC-V full-system configurations need it. `cur_privilege` is an enumeration
that includes `VirtualUser` and `VirtualSupervisor`, so with the privilege as
an input every memory access carried the hypervisor paths of the model, even on
a hart without H. Together with pins of the `mstatus` and `mseccfg` fields that
the model's legalization keeps constant on such a hart, the restriction removes
the multiplication of residual code under dynamic system state: an LR.D with
address translation inlined went from 3m51s and 15 MB to 3.6 s and 545 KB, and
LD with `translateAddr` cut from 1.26 MB to 1.05 MB with no pointer-masking
splits left.

## Changes

* `lib/Specialize/Configured.{h,cpp}`: `parseLabels(text, type)` parses a value
  of an enumeration type that contains `|` into the sorted, unique label
  indices, and returns nothing unless every part is a label and there are at
  least two distinct labels.
* `lib/Specialize/Specializer.h`: `InputInfo::labels`, `LabelPin`,
  `Specializer::labelPins`, `pinnedLabels`, `argLabels`, and `labelsOf` as a
  member.
* `lib/Specialize/PartialEvaluator.cpp`:
  * `run`: a label set pins a leaf of a mutable global outside any array, and
    anything else is "invalid value". The check of a mutable global outside an
    array is a lambda, `mutableOutsideArray`, which the bitvector partial pins
    now use too.
  * `rootInput` and `childInput` record the labels of an input, `scalar` gives
    a read of an enumeration input a dynamic value with those labels, and
    `labelsOf` counts an unread input as holding them, so that a merge of the
    input with other labels keeps the set. Without the last change the merge
    lost the labels whenever one copy had not read the input yet.
  * `argument` records the labels of the argument of an input, and `finalize`
    sets `isa.labels` (an array of label names) on it.
  * `finalize`: at each exit, a pinned enumeration that is static outside its
    labels ends the path with `Unpinned`. Its own unread input, an unread input
    whose labels are all allowed, and a dynamic value whose labels are all
    allowed keep the pin. Any other value is compared at run time: a value with
    known labels with each of them that the pin leaves out, and any other
    value with each allowed label, the failing side ending with `Unpinned`.
  * `finalize`: the exit check of a bitvector partial pin skips only the
    unread input of its own leaf. It used to skip any unread value, so a copy
    of another global (such as `A = B` for records with a pinned field of `A`)
    retired without comparing the pinned bits. The label pins had the same
    flaw, which assignments like `Cur = Other` reach directly, since a store
    keeps an unread enumeration unread.
* `lib/Specialize/Check.cpp`: `draw` takes the `isa.labels` of an argument and
  draws among them. A label-pinned global that is not an argument is given the
  first allowed label when its value is outside the set, and the expected
  outcome is `Unpinned` when the dynamic run leaves the global outside it.
* `docs/ai/using/Configuration.md`, `docs/ai/develop/IR.md`: the label form of
  a pin and the `isa.labels` attribute.
* `test/Specialize/pin-labels.asl` with `Inputs/pin-labels.yaml` and
  `Inputs/pin-labels-unknown.yaml`: roots that read the global (the arm of an
  excluded label and the read of `Guest` it makes are gone), merge it with a
  constant label, write allowed labels, write an excluded label (`Unpinned`),
  write any label (a run-time check of the one excluded label it may hold),
  and copy another enumeration global (a run-time check of every allowed
  label), checked with `--check 300`, and an unknown label as an error. The
  test fails without the `labelsOf` change and without the exit check of
  copied inputs.
* `test/Specialize/partial-pin.asl`: a root that copies a record into one
  whose field has a partial pin. It fails without the exit check of copied
  inputs.

## Intended invariants

* Configurations without label pins specialize exactly as before. The static
  IR of the three `linux-user` configurations is byte-identical to master.
* Label pins are only accepted on a leaf of a mutable global outside any
  array, as for bitvector partial pins.
* The residual function is correct for every state whose pinned enumerations
  hold allowed labels, and a path that leaves one outside ends with
  `Unpinned`.
* Backends other than the checker ignore `isa.labels`. Their own random tests
  compare the backend with the static IR, which agree on every label.

## Limitations

* A comparison with a label does not narrow a value that is still an unread
  input, and later loads of the global see the whole pinned set again, so
  ruling out the allowed labels one by one never decides the last one. A
  `match` over `cur_privilege` keeps a dead fall-through arm. This predates
  the change and is a follow-up.
* The SMT emitter assumes only that an enumeration input lies within its
  type, not within `isa.labels`, as it does not narrow partially pinned
  bitvectors either.

* With the virtual privileges excluded, `SFENCE.VMA` in a RISC-V system
  configuration passes `None()` as the `vmid` operand of the `flush_TLB` cut,
  and the payload of `None()` has no residual width, so the root fails with
  "value of unknown residual type". This is a limitation of cut operands that
  predates the change: a fully pinned `Machine` privilege hits it too.

## Verification

* `check-isakit`: 159 of 159 pass.
* Byte-identical static IR for `spec/{riscv,aarch64,x86_64}/linux-user.yaml`
  compared with master.
* A system-mode RISC-V configuration (privilege pinned to `User | Supervisor |
  Machine`, `satp` free, the constant fields of `mstatus` and `mseccfg[PMM]`
  pinned, the model TLB and `translateAddr` cut) specializes the roots of
  `spec/riscv/integer.yaml` other than `SFENCE.VMA` in 35 s and passes
  `--check=100`.
