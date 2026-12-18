//===- Printer.h - Printer for ISA ASTs -------------------------*- C++ -*-===//
//
// Prints a typed ISA AST in the format of `iii-serialize --dump`.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_INTEL_PRINTER_H
#define ISAKIT_INTEL_PRINTER_H

#include "isakit/Intel/AST.h"
#include "llvm/Support/raw_ostream.h"

namespace isakit::intel {

/// Prints a program in OCaml constructor syntax, one declaration per line,
/// in the format of `iii-serialize --dump`.
void printDump(llvm::raw_ostream &os, const Program &program);

} // namespace isakit::intel

#endif // ISAKIT_INTEL_PRINTER_H
