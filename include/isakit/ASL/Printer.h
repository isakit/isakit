//===- Printer.h - Printers for ASL ASTs ------------------------*- C++ -*-===//
//
// Printers for the typed ASL AST.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_ASL_PRINTER_H
#define ISAKIT_ASL_PRINTER_H

#include "isakit/ASL/AST.h"
#include "llvm/Support/raw_ostream.h"

namespace isakit::asl {

struct PrintOptions {
  /// Annotates nodes with their locations and expressions with their types,
  /// and adds the qualifier and the builtin flag to functions. Annotated
  /// output does not match the format of aslref.
  bool annotate = false;
};

/// Prints a program in the format of `aslref --serialize-typed`. The format
/// omits locations, expression types, function qualifiers, and the builtin
/// flag of functions unless annotations are requested.
void printSerialized(llvm::raw_ostream &os, const Program &program,
                     PrintOptions options = {});

} // namespace isakit::asl

#endif // ISAKIT_ASL_PRINTER_H
