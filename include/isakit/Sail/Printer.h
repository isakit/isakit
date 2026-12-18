//===- Printer.h - Printer for Sail ASTs ------------------------*- C++ -*-===//
//
// Prints the typed Sail AST in the dump format that the isakit Sail plugin
// writes with --isakit-dump, so that the reader can be compared with the AST
// that the type checker produced.
//
// The dump is a header line `sail-ast VERSION "SAIL_VERSION"` followed by one
// line per definition. Nodes are written as `(Constructor field ...)` with the
// constructor names of the Sail AST, and constant constructors without an
// annotation as their bare names. Lists are written as `[a b c]`, absent
// values as `_`, strings in double quotes with `\\`, `\"`, `\n`, `\t`, and
// `\xHH` for other bytes outside the printable range of ASCII, and booleans as
// true and false. An identifier is its name, `(operator "op")`, `(and_bool)`,
// or `(or_bool)`.
//
// Types, n-expressions, and constraints are written in a compact form. A type
// is `?`, an identifier, a type variable, `(fn [args] result)`,
// `(bidir a b)`, `(tuple [types])`, `(app id [args])`, or
// `(exist [vars] constraint type)`, with a type argument written as
// `(nexp n)`, `(type t)`, or `(bool c)` and a variable as `(Int 'n)`,
// `(Type 'a)`, or `(Bool 'b)`. An n-expression is an integer, a variable,
// `(id x)`, `(app f [args])`, `(if c a b)`, `(* a b)`, `(+ a b)`, `(- a b)`,
// `(2^ a)`, or `(neg a)`. A constraint is `(== a b)`, `(!= a b)`, `(>= a b)`,
// `(> a b)`, `(<= a b)`, `(< a b)`, `(in n [values])`, `(& a b)`, `(| a b)`,
// `(app f [args])`, `(id x)`, a variable, true, or false.
//
// The annotation of a node follows its fields inside its parentheses, as
// ` @"file":line:col-line:col` for its location, ` :type` for its type,
// ` $[("name" data) ...]` for its attributes, and ` ![('kid type) ...]` for
// its type instantiation, each present only when known or nonempty. A
// definition annotation is written in braces as the items `@location`,
// `doc block "text"` or `doc line "text"`, `$[attributes]`, and `private`,
// separated by spaces. The remaining forms follow the order of the fields of
// the Sail AST and are given by the printer, which uses lower-case names such
// as `scheme`, `field`, and `member` for parts that have no constructor in
// Sail.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SAIL_PRINTER_H
#define ISAKIT_SAIL_PRINTER_H

#include "isakit/Sail/AST.h"
#include "llvm/Support/raw_ostream.h"

namespace isakit::sail {

/// Prints a program in the dump format of the isakit Sail plugin.
void printDump(llvm::raw_ostream &os, const Program &program);

} // namespace isakit::sail

#endif // ISAKIT_SAIL_PRINTER_H
