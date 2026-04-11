#ifndef SLKIT_FRONTEND_ASTDUMP_H
#define SLKIT_FRONTEND_ASTDUMP_H

#include "slkit/Frontend/AST.h"
#include "llvm/Support/raw_ostream.h"

namespace slkit {
namespace ast {

/// Print a human-readable dump of the AST to the given stream.
void dump(const AST &ast, llvm::raw_ostream &os);

/// Print a single declaration.
void dump(const Decl &decl, llvm::raw_ostream &os);

/// Print a single expression.
void dump(const Expr &expr, llvm::raw_ostream &os);

/// Print a single statement.
void dump(const Stmt &stmt, llvm::raw_ostream &os);

/// Print a single type.
void dump(const Ty &ty, llvm::raw_ostream &os);

} // namespace ast
} // namespace slkit

#endif // SLKIT_FRONTEND_ASTDUMP_H
