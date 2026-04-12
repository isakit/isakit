I am starting a project called SLKit (Specification Language Toolkit), which will be an MLIR-based compiler for specification languages. The first language we will support is the Architecture Specification Language (ASL), used by Arm to specify the AArch64 ISA. We will use CIRCT (see `circt/`) as a dependnecy and use a similar approach to them: supporting frontends via a dedicated dialect, and then lowering to a "core" set of generic dialects, before lowering those to output formats/dialects.

For ASL we will have an ASL dialect that will match the AST ops produced by the reference implementation (`aslref`, source code in `reference/herdtools7`), and our tool will load a serialized AST produced by `aslref` into an `asl` dialect. Then we will lower ASL to a set of core dialects:

* `comb` for static bitvectors -- provided by CIRCT.
* `hw` for types (records/arrays) -- provided by CIRCT.
* `scf/cf` for control flow -- provided by MLIR.
* `func` for functions -- provided by MLIR.
* `ap` for arbitrary precision integers and reals -- new dialect that we will implement.
* `ecf` for exceptional control flow -- new dialect that we will implement.
* `dyn` for dynamically sized bitvectors -- new dialect that we will implement.
* `var` for local and global mutable state -- new dialect that we will implement.
