//===- CEmitter.h - ASL to C code emitter -----------------------*- C++ -*-===//

#ifndef ASLKIT_CODEGEN_CEMITTER_H
#define ASLKIT_CODEGEN_CEMITTER_H

#include "aslkit/AST/AST.h"
#include "aslkit/Sema/Env.h"
#include "aslkit/Sema/TypeInfo.h"
#include <cstdio>
#include <string>

namespace aslkit {

class CEmitter {
public:
  CEmitter(Env &env, std::FILE *out);

  void emitSpecification(Specification &spec);
  void emitDecl(Decl &decl);

private:
  void emitFunc(Decl &decl);
  void emitStmt(Stmt &s);
  void emitStmtList(std::vector<StmtPtr> &stmts);
  void emitAssign(Stmt &s);
  void emitLocalDecl(Stmt &s);
  void emitIf(Stmt &s);
  void emitFor(Stmt &s);
  void emitCase(Stmt &s);
  void emitReturn(Stmt &s);

  // Emit an expression. Returns a string containing the C expression.
  std::string emitExpr(Expr &e);
  std::string emitBinop(Expr &e);
  std::string emitUnop(Expr &e);
  std::string emitCall(Expr &e);
  std::string emitSlice(Expr &e);
  std::string emitField(Expr &e);
  std::string emitLiteral(Expr &e);

  // Emit an expression on the LHS of an assignment (setter calls).
  void emitSetterCall(Expr &lhs, const std::string &rhs);

  // Type helpers
  std::string cTypeName(TyInfo *ty);
  bool isIntegerTy(TyInfo *ty);
  bool isBvTy(TyInfo *ty);
  bool isBoolTy(TyInfo *ty);

  // Output helpers
  void emit(const char *fmt, ...);
  void indent();
  void dedent();

  Env &env;
  std::FILE *out;
  int indentLevel = 0;
  int tmpCounter = 0;

  std::string freshTmp();
};

} // namespace aslkit

#endif // ASLKIT_CODEGEN_CEMITTER_H
