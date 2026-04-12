SLKit (Specification Language Toolkit) is an MLIR-based compiler for
specification languages. The first language we support is the Architecture
Specification Language (ASL), used by Arm to specify the AArch64 ISA. We use
CIRCT (see `circt/`) as a dependency for hardware-oriented types and ops.

IRGen lowers the ASL AST (produced by `aslref`) directly to a combination of
MLIR dialects. There is no intermediate ASL-specific dialect; ASL constructs
are mapped to core ops during IRGen.

Dialects used:

* `comb` for static bitvector operations -- provided by CIRCT.
* `hw` for aggregate types (structs/arrays) -- provided by CIRCT.
* `cf` for unstructured control flow (statements) -- provided by MLIR.
* `scf` for structured control flow (conditional expressions) -- provided by MLIR.
* `func` for functions -- provided by MLIR.
* `arith` for constants and basic arithmetic -- provided by MLIR.
* `var` for mutable local/global variables (with mem2reg and SROA support) -- new dialect.
* `ap` for arbitrary precision integers and reals -- new dialect.
* `ecf` for exceptional control flow (try/catch/throw) -- new dialect.
* `dyn` for dynamically sized bitvectors -- new dialect.
