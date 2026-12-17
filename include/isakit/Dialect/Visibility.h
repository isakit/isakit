//===- Visibility.h - Symbol visibility in assembly formats -----*- C++ -*-===//
//
// Parsing and printing of an optional symbol visibility keyword, for use as a
// custom directive in assembly formats.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_DIALECT_VISIBILITY_H
#define ISAKIT_DIALECT_VISIBILITY_H

#include "mlir/IR/OpImplementation.h"

namespace isakit {

/// Parses an optional visibility keyword.
inline mlir::ParseResult parseVisibility(mlir::OpAsmParser &parser,
                                         mlir::StringAttr &visibility) {
  llvm::StringRef keyword;
  if (succeeded(parser.parseOptionalKeyword(&keyword,
                                            {"public", "private", "nested"})))
    visibility = parser.getBuilder().getStringAttr(keyword);
  return mlir::success();
}

/// Prints the visibility keyword and a space when there is a visibility.
inline void printVisibility(mlir::OpAsmPrinter &printer, mlir::Operation *,
                            mlir::StringAttr visibility) {
  if (visibility)
    printer << visibility.getValue() << " ";
}

} // namespace isakit

#endif // ISAKIT_DIALECT_VISIBILITY_H
