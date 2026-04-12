#ifndef SLKIT_FRONTEND_ASTPRINT_H
#define SLKIT_FRONTEND_ASTPRINT_H

#include "slkit/Frontend/AST.h"
#include "llvm/Support/raw_ostream.h"

namespace slkit {
namespace ast {

/// Pretty-print ASL source code from the AST.
void print(const AST &ast, llvm::raw_ostream &os);

/// Pretty-print a single declaration.
void print(const Decl &decl, llvm::raw_ostream &os);

/// Pretty-print a single expression.
void print(const Expr &expr, llvm::raw_ostream &os);

/// Pretty-print a single statement.
void print(const Stmt &stmt, llvm::raw_ostream &os);

/// Pretty-print a single type.
void print(const Ty &ty, llvm::raw_ostream &os);

} // namespace ast
} // namespace slkit

#endif // SLKIT_FRONTEND_ASTPRINT_H
