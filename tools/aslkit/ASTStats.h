#ifndef ASLKIT_ASTSTATS_H
#define ASLKIT_ASTSTATS_H

#include "aslkit/Frontend/AST.h"
#include "llvm/Support/raw_ostream.h"
#include <vector>

namespace aslkit {

struct ASTStats {
  // Expressions
  size_t eLiteral = 0, eVar = 0, eATC = 0, eBinop = 0, eUnop = 0;
  size_t eCall = 0, eSlice = 0, eCond = 0, eGetArray = 0, eGetEnumArray = 0;
  size_t eGetField = 0, eGetFields = 0, eGetCollectionFields = 0;
  size_t eGetItem = 0, eRecord = 0, eTuple = 0, eArray = 0;
  size_t eEnumArray = 0, eArbitrary = 0, ePattern = 0;
  // Statements
  size_t sPass = 0, sSeq = 0, sDecl = 0, sAssign = 0, sCall = 0;
  size_t sReturn = 0, sCond = 0, sAssert = 0, sFor = 0, sWhile = 0;
  size_t sRepeat = 0, sThrow = 0, sTry = 0, sPrint = 0;
  size_t sUnreachable = 0, sPragma = 0;
  // L-expressions
  size_t leDiscard = 0, leVar = 0, leSlice = 0, leSetArray = 0;
  size_t leSetEnumArray = 0, leSetField = 0, leSetFields = 0;
  size_t leSetCollectionFields = 0, leDestructuring = 0;
  // Declarations
  size_t ldiVar = 0, ldiTuple = 0;

  void walkExpr(const ast::Expr &e);
  void walkLExpr(const ast::LExpr &le);
  void walkStmt(const ast::Stmt &s);
  void walk(const std::vector<ast::Decl> &decls);
  void print(llvm::raw_ostream &os);
};

} // namespace aslkit

#endif // ASLKIT_ASTSTATS_H
