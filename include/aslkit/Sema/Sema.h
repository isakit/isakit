//===- Sema.h - ASL type checker ----------------------------------*- C++ -*-===//

#ifndef ASLKIT_SEMA_SEMA_H
#define ASLKIT_SEMA_SEMA_H

#include "aslkit/AST/AST.h"
#include "aslkit/Sema/Env.h"
#include "aslkit/Sema/TypeInfo.h"
#include <optional>

namespace aslkit {

class Sema {
public:
  // Phase 1: build global environment from all declarations.
  void buildGlobalEnv(Specification &spec);

  // Phase 2: type-check and annotate each function body.
  bool checkAll(Specification &spec);

  Env &getEnv() { return env; }

private:
  // Phase 1 helpers
  TyInfo resolveType(Type &astTy);
  void registerDecl(Decl &decl);

  // Static expression evaluation (returns value for constant expressions).
  std::optional<int64_t> tryEvalConstant(const Expr &e);

  // Phase 2: check a single declaration body
  bool checkDecl(Decl &decl);
  bool checkFunc(Decl &decl);

  // Statements
  bool checkStmt(Stmt &s);
  bool checkStmtList(std::vector<StmtPtr> &stmts);
  bool checkAssign(Stmt &s);
  bool checkLocalDecl(Stmt &s);
  bool checkIf(Stmt &s);
  bool checkFor(Stmt &s);
  bool checkCase(Stmt &s);

  // Expressions: annotate and return the resolved type
  TyInfo annotateExpr(Expr &e);
  TyInfo annotateLiteral(Expr &e);
  TyInfo annotateIdent(Expr &e);
  TyInfo annotateBinop(Expr &e);
  TyInfo annotateUnop(Expr &e);
  TyInfo annotateCall(Expr &e);
  TyInfo annotateSlice(Expr &e);
  TyInfo annotateField(Expr &e);
  TyInfo annotateConditional(Expr &e);
  TyInfo annotateTuple(Expr &e);
  TyInfo annotateCast(Expr &e);

  // Mark an expression as a setter (LHS of assignment)
  void markSetter(Expr &e);

  // Type validation helpers
  const TyInfo &resolveStructure(const TyInfo &ty);
  bool isIntegerLike(const TyInfo &ty);
  bool isBitsLike(const TyInfo &ty);
  bool isBoolLike(const TyInfo &ty);

  // Parameter substitution: resolve a TyInfo by re-evaluating dynamic
  // widths/constraints with the current environment (after pushing parameter
  // bindings).
  TyInfo resolveWithParams(const TyInfo &ty);

  // Error reporting
  bool error(SourceLocation loc, const char *msg);
  bool error(SourceLocation loc, const std::string &msg);

  Env env;
  int errors = 0;

  // Current function return type (set during checkFunc/checkDecl).
  TyInfo currentReturnType;
  bool hasCurrentReturnType = false;
};

} // namespace aslkit

#endif // ASLKIT_SEMA_SEMA_H
