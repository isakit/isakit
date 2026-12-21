# Typed roots

## Summary

A root without an encoding whose function takes arguments other than the
unit value now takes them as inputs, and returns its result as outputs. This
lets a runtime call a function of the specification other than the step of
one instruction, such as the address translation of RISC-V
(`translateAddr(gva, access, p)`), which a full-system simulator calls on a
miss of its TLB. Before, such a root was the error "takes N arguments,
expected 0".

Each scalar leaf of an argument is an input named `argument:<path>` (for
example `argument:gva.Virtaddr`), read lazily like a leaf of a global, and
each scalar leaf of the result is an output named `result:<path>`, or
`result` for a scalar result. The widths of the arguments come from the
frontend: the Sail importer gives each root that takes arguments a function
that returns an unspecified value of each argument with the shape its Sail
type gives it, which the specializer evaluates with the configuration.

## Changes

* `lib/SailImport/Import.cpp`, `include/isakit/Sail/Import.h`:
  * `importArguments`: for each root of `ImportOptions::roots` with one
    clause and arguments other than the unit value, names the arguments with
    `isa.name` after the identifiers their patterns bind (`argN` otherwise,
    or when a name repeats), and adds a private function
    `<root>.arguments` returning `unspecified(type)` for each argument, named
    in the root's `isa.arguments`. When a shape cannot be evaluated, the
    function is erased and the root gets no `isa.arguments`.
  * A function that the configuration cuts and that is also a root keeps its
    body, so `system.yaml` can cut `translateAddr` in instructions and take it
    as a root.
* `include/isakit/Specialize/Config.h`, `lib/Specialize/Config.cpp`: an entry
  of `functions` may have `arguments`, a map from argument paths to values
  written as pinned values. It is an error together with `encoding`.
* `lib/Specialize/Configured.{h,cpp}`: `resolveFields` and `formatFields` hold
  the walk over fields and elements that `resolvePath` and `formatPath` share,
  and `ArgumentPath`, `resolveArgument`, and `formatArgument` name paths of
  arguments by the `isa.name` of the argument.
* `lib/Specialize/PartialEvaluator.cpp`, `lib/Specialize/Specializer.h`:
  * `specializeRoot` decides `typedRoot`, reports an argument path of the
    configuration that the root does not have, a configuration of arguments
    for a root that takes none, and a root with more than one result, and
    calls the shape function on the machine. `rootArgument` builds each
    argument: a structure is an aggregate of its fields, an array is an error,
    a leaf of zero width or of an enumeration of one label is static, a leaf
    that the configuration gives a value is static, and any other leaf is an
    unread input (`InputInfo::parameter`) that a configured pattern or set of
    labels restricts. An integer leaf without a value is an error, since its
    range is unknown.
  * `inputName` and `describeInput` name inputs `global:` or `argument:` and
    describe them in errors.
  * A return from the root frame of a typed root records the returned values
    in `Exit::results`, and `finalize` adds an output for each scalar leaf of
    the result type that some exit defines, typed by `unionType`, with poison
    on the exits that do not return.
  * `materialize` treats a static string as an unspecified value, since a
    string has no residual form. A root that lets an exception of Sail
    escape returns its message in the payload.
* `lib/Specialize/Check.cpp`: for a typed root, the dynamic run takes the
  shapes from the shape function, the configured values, the drawn inputs,
  and the configured patterns, and each `result` output is compared with the
  leaf of the returned value on paths that retire.
* `lib/Model/Interface.cpp`, `include/isakit/Model/Model.h`: the interface
  accepts `argument:` inputs and `result` outputs, and `takesArguments` tells
  whether a root has them.
* `lib/C/Emitter.cpp`: a typed root is `isakit_root_<name>(s, const struct
  isakit_root_<name>_args *a, struct isakit_root_<name>_result *r)`, with a
  field for each leaf (`char unused` when there is none), and the checks fill
  `a` and compare `r`. Typed roots have no encoding, so they are not decoded.
* `lib/Lean/Emitter.cpp`, `lib/SMT/Emitter.cpp`: a typed root is an error.
* `tools/isakit/isakit.cpp`: the new field of `Root` in an initializer.
* `spec/riscv/system.yaml`: also cuts `lookup_TLB`, `add_to_TLB`, and
  `write_TLB`, which only the translation reaches, so that a translation root
  has no TLB state of the model.
* Docs: `docs/ai/develop/IR.md`, `docs/ai/using/Configuration.md`,
  `docs/ai/develop/Backends.md`.
* Tests:
  * `test/SailImport/cuts.sail`: `locate` takes a bitvector and a union and
    returns a `result` of a structure, with `--check 200`, and `locate_read`
    gives the union a constructor in the configuration, which leaves only the
    inputs of that arm. Three configurations check the errors for an unknown
    argument path, arguments with an encoding, and arguments for a root that
    takes none.
  * `test/SailImport/riscv.test`: `translate_load`, the translation of a data
    load at the privileges of the hart, in the SYSTEM run with `--check 50`.
  * `test/C/arguments.mlir`: the structures and signature of a typed root in
    the header, 200 C checks, and the errors of the Lean and SMT-LIB
    backends.

## Intended invariants

* Configurations without typed roots specialize as before. The static IR of
  the three `linux-user` configurations and of `linux-system.yaml` is
  byte-identical to the checked versions.
* A typed root is correct for every argument that matches its configured
  values, patterns, and labels.
* The leaves of a union argument that a path does not read are not inputs.

## Limitations

* Only the Sail importer gives argument shapes. A typed root of ASL or Intel
  specifications is the error "takes arguments whose shapes the frontend does
  not give".
* Integer and array arguments are supported only through a value in the
  configuration.
* A root returns at most one value.
* The Lean and SMT-LIB backends do not support typed roots.
* A configuration that names only a typed root fails on pins of globals that
  the root does not reach, since the importer imports only what roots reach.
* `translateAddr` with every argument free does not specialize in reasonable
  time. A root per access kind, as in the test, does in about 3 seconds.

## Verification

* `check-isakit`: all pass.
* `translate_load` on `system.yaml` passes `--check=200`, and its C model
  passes 300 C checks.
* A mutation that zeroes multi-bit result outputs makes `--check` report the
  wrong `Ok.addr` of `locate` on every trial.
