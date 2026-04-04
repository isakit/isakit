//===- Sema.cpp - ASL type checker implementation -------------------------===//

#include "aslkit/Sema/Sema.h"
#include <cassert>
#include <cstdio>

namespace aslkit {

//===----------------------------------------------------------------------===//
// Error reporting
//===----------------------------------------------------------------------===//

bool Sema::error(SourceLocation loc, const char *msg) {
  if (loc.isValid())
    std::fprintf(stderr, "%.*s:%u:%u: type error: %s\n",
                 static_cast<int>(loc.filename.size()), loc.filename.data(),
                 loc.line, loc.column, msg);
  else
    std::fprintf(stderr, "type error: %s\n", msg);
  errors++;
  return true;
}

//===----------------------------------------------------------------------===//
// Phase 1: Build global environment
//===----------------------------------------------------------------------===//

TyInfo Sema::resolveType(Type &astTy) {
  switch (astTy.kind) {
  case TypeKind::Integer:
    return TyInfo::makeInteger();
  case TypeKind::Real:
    return TyInfo::makeReal();
  case TypeKind::Boolean:
    return TyInfo::makeBoolean();
  case TypeKind::String:
    return TyInfo::makeString();
  case TypeKind::Bit:
    return TyInfo::makeBit();
  case TypeKind::Bits: {
    int64_t w = -1;
    // Try to extract a constant width
    if (astTy.width && astTy.width->kind == ExprKind::IntLit) {
      w = std::stoll(astTy.width->litValue);
    }
    return TyInfo::makeBits(w);
  }
  case TypeKind::Named: {
    // Check if it resolves to a known type
    if (TyInfo *t = env.lookupType(astTy.name))
      return *t;
    return TyInfo::makeNamed(astTy.name);
  }
  case TypeKind::Tuple: {
    std::vector<TyInfo> elems;
    for (auto &e : astTy.elements)
      elems.push_back(resolveType(*e));
    return TyInfo::makeTuple(std::move(elems));
  }
  case TypeKind::Array:
    return TyInfo::makeNamed("__array");
  case TypeKind::Enumeration:
    return TyInfo::makeEnum("", astTy.fieldNames);
  case TypeKind::Record:
  case TypeKind::Exception: {
    std::vector<TyInfo> fieldTypes;
    for (auto &e : astTy.elements)
      fieldTypes.push_back(resolveType(*e));
    return TyInfo::makeRecord("", astTy.fieldNames, std::move(fieldTypes));
  }
  }
  return TyInfo::makeInteger();
}

void Sema::registerDecl(Decl &decl) {
  switch (decl.kind) {
  case DeclKind::TypeDecl: {
    if (decl.typeExpr) {
      TyInfo ty = resolveType(*decl.typeExpr);
      ty.name = decl.name;
      env.addType(decl.name, ty);

      // Register enum values
      if (ty.kind == TyKind::Enum) {
        for (auto &val : ty.fieldNames)
          env.addEnumValue(val, decl.name);
      }

      // Register record/exception field info under the type name
      if (ty.kind == TyKind::Record || ty.kind == TyKind::Exception) {
        // Also register as a named type for lookups
        env.addType(decl.name, ty);
      }
    }
    break;
  }

  case DeclKind::Func: {
    FuncSig sig;
    sig.name = decl.name;
    sig.isPure = (decl.qualifier == Qualifier::Pure);
    sig.isReadonly = (decl.qualifier == Qualifier::Readonly);
    for (auto &p : decl.typeParams)
      sig.typeParamNames.push_back(p.name);
    for (auto &a : decl.funcArgs) {
      TyInfo argTy = a.type ? resolveType(*a.type) : TyInfo::makeInteger();
      sig.args.emplace_back(a.name, argTy);
    }
    if (decl.returnType) {
      sig.returnType = resolveType(*decl.returnType);
      sig.hasReturn = true;
    }
    env.addFunc(decl.name, sig);
    break;
  }

  case DeclKind::Accessor: {
    // Register as two functions: getter and setter
    FuncSig getter;
    getter.name = decl.name;
    getter.isAccessor = true;
    getter.isReadonly = true;
    for (auto &p : decl.typeParams)
      getter.typeParamNames.push_back(p.name);
    for (auto &a : decl.funcArgs) {
      TyInfo argTy = a.type ? resolveType(*a.type) : TyInfo::makeInteger();
      getter.args.emplace_back(a.name, argTy);
    }
    if (decl.accessorType) {
      getter.returnType = resolveType(*decl.accessorType);
      getter.hasReturn = true;
    }
    env.addFunc(decl.name, getter);
    break;
  }

  case DeclKind::GlobalVar:
  case DeclKind::GlobalConst:
  case DeclKind::GlobalLet:
  case DeclKind::Config: {
    TyInfo ty = TyInfo::makeInteger();
    if (decl.varType)
      ty = resolveType(*decl.varType);
    env.addGlobal(decl.name, ty);
    break;
  }

  case DeclKind::Pragma:
    break;
  }
}

void Sema::buildGlobalEnv(Specification &spec) {
  for (auto &decl : spec.decls)
    registerDecl(*decl);
}

//===----------------------------------------------------------------------===//
// Phase 2: Type check all declaration bodies
//===----------------------------------------------------------------------===//

bool Sema::checkAll(Specification &spec) {
  errors = 0;
  for (auto &decl : spec.decls) {
    if (decl->kind == DeclKind::Func || decl->kind == DeclKind::Accessor)
      checkDecl(*decl);
  }
  return errors == 0;
}

bool Sema::checkDecl(Decl &decl) {
  if (decl.kind == DeclKind::Func)
    return checkFunc(decl);

  if (decl.kind == DeclKind::Accessor) {
    // Check getter and setter bodies
    env.pushScope();
    for (auto &a : decl.funcArgs) {
      TyInfo argTy = a.type ? resolveType(*a.type) : TyInfo::makeInteger();
      env.addLocal(a.name, argTy);
    }
    if (decl.accessorType) {
      TyInfo accTy = resolveType(*decl.accessorType);
      env.addLocal(decl.accessorVar, accTy);
    }
    checkStmtList(decl.getterBody);
    checkStmtList(decl.setterBody);
    env.popScope();
    return true;
  }

  return true;
}

bool Sema::checkFunc(Decl &decl) {
  env.pushScope();

  // Add type parameters as integer locals
  for (auto &p : decl.typeParams)
    env.addLocal(p.name, TyInfo::makeInteger());

  // Add function arguments
  for (auto &a : decl.funcArgs) {
    TyInfo argTy = a.type ? resolveType(*a.type) : TyInfo::makeInteger();
    env.addLocal(a.name, argTy);
  }

  checkStmtList(decl.body);
  env.popScope();
  return true;
}

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

bool Sema::checkStmtList(std::vector<StmtPtr> &stmts) {
  for (auto &s : stmts)
    checkStmt(*s);
  return true;
}

bool Sema::checkStmt(Stmt &s) {
  switch (s.kind) {
  case StmtKind::Assign:
    return checkAssign(s);

  case StmtKind::VarDecl:
  case StmtKind::ConstDecl:
  case StmtKind::LetDecl:
    return checkLocalDecl(s);

  case StmtKind::If:
    return checkIf(s);

  case StmtKind::For:
    return checkFor(s);

  case StmtKind::Case:
    return checkCase(s);

  case StmtKind::While:
    if (s.cond)
      annotateExpr(*s.cond);
    checkStmtList(s.loopBody);
    return true;

  case StmtKind::Repeat:
    checkStmtList(s.loopBody);
    if (s.cond)
      annotateExpr(*s.cond);
    return true;

  case StmtKind::Return:
    if (s.init)
      annotateExpr(*s.init);
    return true;

  case StmtKind::Assert:
    if (s.cond)
      annotateExpr(*s.cond);
    return true;

  case StmtKind::Call:
    if (s.init)
      annotateExpr(*s.init);
    return true;

  case StmtKind::Throw:
    if (s.init)
      annotateExpr(*s.init);
    return true;

  case StmtKind::Try:
    checkStmtList(s.tryBody);
    for (auto &c : s.catchers)
      checkStmtList(c.body);
    return true;

  case StmtKind::Print:
    for (auto &a : s.printArgs)
      annotateExpr(*a);
    return true;

  case StmtKind::Pass:
  case StmtKind::Unreachable:
  case StmtKind::Pragma:
    return true;
  }
  return true;
}

bool Sema::checkAssign(Stmt &s) {
  if (s.rhs)
    annotateExpr(*s.rhs);
  if (s.lhs) {
    annotateExpr(*s.lhs);
    markSetter(*s.lhs);
  }
  return true;
}

bool Sema::checkLocalDecl(Stmt &s) {
  TyInfo ty = TyInfo::makeInteger();

  if (s.init)
    ty = annotateExpr(*s.init);

  if (s.type)
    ty = resolveType(*s.type);

  if (!s.name.empty()) {
    env.addLocal(s.name, ty);
  }
  for (auto &dn : s.declNames) {
    if (dn != "-")
      env.addLocal(dn, ty);
  }
  return true;
}

bool Sema::checkIf(Stmt &s) {
  if (s.cond)
    annotateExpr(*s.cond);
  checkStmtList(s.thenBody);
  checkStmtList(s.elseBody);
  return true;
}

bool Sema::checkFor(Stmt &s) {
  env.pushScope();
  env.addLocal(s.forVar, TyInfo::makeInteger());
  if (s.forStart)
    annotateExpr(*s.forStart);
  if (s.forEnd)
    annotateExpr(*s.forEnd);
  checkStmtList(s.forBody);
  env.popScope();
  return true;
}

bool Sema::checkCase(Stmt &s) {
  if (s.caseExpr)
    annotateExpr(*s.caseExpr);
  for (auto &alt : s.alts) {
    for (auto &p : alt.patterns)
      annotateExpr(*p);
    if (alt.whereClause)
      annotateExpr(*alt.whereClause);
    checkStmtList(alt.body);
  }
  checkStmtList(s.otherwise);
  return true;
}

//===----------------------------------------------------------------------===//
// Expressions
//===----------------------------------------------------------------------===//

TyInfo Sema::annotateExpr(Expr &e) {
  TyInfo ty;

  switch (e.kind) {
  case ExprKind::IntLit:
  case ExprKind::RealLit:
  case ExprKind::BoolLit:
  case ExprKind::BitvectorLit:
  case ExprKind::MaskLit:
  case ExprKind::StringLit:
    ty = annotateLiteral(e);
    break;

  case ExprKind::Ident:
    ty = annotateIdent(e);
    break;

  case ExprKind::Binary:
    ty = annotateBinop(e);
    break;

  case ExprKind::Unary:
    ty = annotateUnop(e);
    break;

  case ExprKind::Call:
    ty = annotateCall(e);
    break;

  case ExprKind::Slice:
    ty = annotateSlice(e);
    break;

  case ExprKind::Field:
    ty = annotateField(e);
    break;

  case ExprKind::ArrayAccess:
    if (e.lhs)
      annotateExpr(*e.lhs);
    if (e.rhs)
      annotateExpr(*e.rhs);
    ty = TyInfo::makeInteger();
    break;

  case ExprKind::Conditional:
    ty = annotateConditional(e);
    break;

  case ExprKind::Tuple:
    ty = annotateTuple(e);
    break;

  case ExprKind::AsCast:
  case ExprKind::AsConstraint:
    ty = annotateCast(e);
    break;

  case ExprKind::Paren:
    if (e.operand)
      ty = annotateExpr(*e.operand);
    break;

  case ExprKind::Arbitrary:
    if (e.asType)
      ty = resolveType(*e.asType);
    break;

  case ExprKind::Record:
  case ExprKind::Unknown:
    ty = TyInfo::makeNamed(e.name);
    for (auto &el : e.elements)
      annotateExpr(*el);
    break;

  case ExprKind::InSet:
    if (e.lhs)
      annotateExpr(*e.lhs);
    for (auto &el : e.elements)
      annotateExpr(*el);
    ty = TyInfo::makeBoolean();
    break;

  case ExprKind::MaskEq:
  case ExprKind::MaskNe:
    if (e.lhs)
      annotateExpr(*e.lhs);
    ty = TyInfo::makeBoolean();
    break;
  }

  e.ty = env.alloc(ty);
  return ty;
}

TyInfo Sema::annotateLiteral(Expr &e) {
  switch (e.kind) {
  case ExprKind::IntLit:
    return TyInfo::makeInteger();
  case ExprKind::RealLit:
    return TyInfo::makeReal();
  case ExprKind::BoolLit:
    return TyInfo::makeBoolean();
  case ExprKind::BitvectorLit: {
    // Count bits in the literal (ignore spaces and quotes)
    int64_t nbits = 0;
    for (char c : e.litValue)
      if (c == '0' || c == '1')
        nbits++;
    return TyInfo::makeBits(nbits);
  }
  case ExprKind::MaskLit: {
    int64_t nbits = 0;
    for (char c : e.litValue)
      if (c == '0' || c == '1' || c == 'x')
        nbits++;
    return TyInfo::makeBits(nbits);
  }
  case ExprKind::StringLit:
    return TyInfo::makeString();
  default:
    return TyInfo::makeInteger();
  }
}

TyInfo Sema::annotateIdent(Expr &e) {
  // Check local/global variables
  if (TyInfo *t = env.lookupVar(e.name))
    return *t;

  // Check enum values
  if (std::string *enumType = env.lookupEnumValue(e.name)) {
    if (TyInfo *t = env.lookupType(*enumType))
      return *t;
    return TyInfo::makeNamed(*enumType);
  }

  // Check if it's a type used as a value (e.g., named constants)
  if (TyInfo *t = env.lookupType(e.name))
    return *t;

  // Unknown identifier -- could be a function used as a value, or a global
  // we haven't seen yet. Default to integer.
  return TyInfo::makeInteger();
}

TyInfo Sema::annotateBinop(Expr &e) {
  TyInfo lhsTy, rhsTy;
  if (e.lhs)
    lhsTy = annotateExpr(*e.lhs);
  if (e.rhs)
    rhsTy = annotateExpr(*e.rhs);

  switch (e.binaryOp) {
  // Comparison operators always return boolean
  case BinaryOp::Eq:
  case BinaryOp::Ne:
  case BinaryOp::Lt:
  case BinaryOp::Le:
  case BinaryOp::Gt:
  case BinaryOp::Ge:
    return TyInfo::makeBoolean();

  // Boolean operators return boolean
  case BinaryOp::BoolAnd:
  case BinaryOp::BoolOr:
  case BinaryOp::Implies:
  case BinaryOp::Iff:
  case BinaryOp::In:
    return TyInfo::makeBoolean();

  // Bitwise operators preserve bitvector type
  case BinaryOp::And:
  case BinaryOp::Or:
  case BinaryOp::Xor:
    if (lhsTy.isBitvector())
      return lhsTy;
    return TyInfo::makeBoolean();

  // Concatenation produces a wider bitvector
  case BinaryOp::Concat:
    if (lhsTy.isBitvector() && rhsTy.isBitvector()) {
      int64_t w = -1;
      if (lhsTy.width >= 0 && rhsTy.width >= 0)
        w = lhsTy.width + rhsTy.width;
      return TyInfo::makeBits(w);
    }
    return TyInfo::makeBits(-1);

  // Append (++) is like concat
  case BinaryOp::Append:
    return TyInfo::makeBits(-1);

  // Arithmetic: if either operand is bitvector, result is bitvector
  case BinaryOp::Add:
  case BinaryOp::Sub:
    if (lhsTy.isBitvector())
      return lhsTy;
    if (rhsTy.isBitvector())
      return rhsTy;
    return TyInfo::makeInteger();

  case BinaryOp::Mul:
  case BinaryOp::Div:
  case BinaryOp::DivRM:
  case BinaryOp::Mod:
  case BinaryOp::Exp:
    return TyInfo::makeInteger();

  // Shifts: result has type of LHS
  case BinaryOp::Shl:
  case BinaryOp::Shr:
    if (lhsTy.isBitvector())
      return lhsTy;
    return TyInfo::makeInteger();
  }

  return TyInfo::makeInteger();
}

TyInfo Sema::annotateUnop(Expr &e) {
  TyInfo operandTy;
  if (e.operand)
    operandTy = annotateExpr(*e.operand);

  switch (e.unaryOp) {
  case UnaryOp::BoolNot:
    return TyInfo::makeBoolean();
  case UnaryOp::Not:
    return operandTy; // bitwise NOT preserves type
  case UnaryOp::Neg:
    if (operandTy.isBitvector())
      return operandTy;
    return TyInfo::makeInteger();
  }
  return TyInfo::makeInteger();
}

TyInfo Sema::annotateCall(Expr &e) {
  // Annotate type parameters
  for (auto &p : e.params)
    annotateExpr(*p);
  // Annotate arguments
  for (auto &a : e.args)
    annotateExpr(*a);

  // Look up the function signature
  FuncSig *sig = env.lookupFunc(e.callee);
  if (!sig) {
    // Check if it's a type constructor or enum
    if (env.lookupType(e.callee))
      return TyInfo::makeNamed(e.callee);
    return TyInfo::makeInteger();
  }

  if (sig->hasReturn)
    return sig->returnType;

  return TyInfo::makeInteger();
}

TyInfo Sema::annotateSlice(Expr &e) {
  TyInfo baseTy;
  if (e.lhs)
    baseTy = annotateExpr(*e.lhs);

  for (auto &s : e.slices) {
    if (s.lo)
      annotateExpr(*s.lo);
    if (s.hi)
      annotateExpr(*s.hi);
  }

  // Single-element slice of a bitvector returns a bit
  if (e.slices.size() == 1 && e.slices[0].kind == Slice::Single)
    return TyInfo::makeBit();

  // Range slice returns a bitvector with computed width
  if (e.slices.size() == 1) {
    auto &s = e.slices[0];
    if (s.kind == Slice::Range && s.lo && s.hi) {
      // Try to compute width statically
      if (s.lo->kind == ExprKind::IntLit && s.hi->kind == ExprKind::IntLit) {
        int64_t hi = std::stoll(s.lo->litValue); // lo in AST is the first expr
        int64_t lo = std::stoll(s.hi->litValue);
        return TyInfo::makeBits(hi - lo + 1);
      }
    }
    if (s.kind == Slice::PlusWidth && s.hi) {
      if (s.hi->kind == ExprKind::IntLit)
        return TyInfo::makeBits(std::stoll(s.hi->litValue));
    }
  }

  return TyInfo::makeBits(-1);
}

TyInfo Sema::annotateField(Expr &e) {
  TyInfo baseTy;
  if (e.lhs)
    baseTy = annotateExpr(*e.lhs);

  // If the base is a record/named type, look up the field type
  if (baseTy.isNamed()) {
    TyInfo *resolved = env.lookupType(baseTy.name);
    if (resolved && (resolved->kind == TyKind::Record ||
                     resolved->kind == TyKind::Exception)) {
      for (size_t i = 0; i < resolved->fieldNames.size(); i++) {
        if (resolved->fieldNames[i] == e.fieldName)
          return resolved->elements[i];
      }
    }
  }
  if (baseTy.kind == TyKind::Record || baseTy.kind == TyKind::Exception) {
    for (size_t i = 0; i < baseTy.fieldNames.size(); i++) {
      if (baseTy.fieldNames[i] == e.fieldName)
        return baseTy.elements[i];
    }
  }

  // Bitvector field access returns a bitvector
  if (baseTy.isBitvector())
    return TyInfo::makeBits(-1);

  return TyInfo::makeInteger();
}

TyInfo Sema::annotateConditional(Expr &e) {
  if (e.cond)
    annotateExpr(*e.cond);
  TyInfo thenTy;
  if (e.thenExpr)
    thenTy = annotateExpr(*e.thenExpr);
  if (e.elseExpr)
    annotateExpr(*e.elseExpr);
  return thenTy;
}

TyInfo Sema::annotateTuple(Expr &e) {
  std::vector<TyInfo> elems;
  for (auto &el : e.elements)
    elems.push_back(annotateExpr(*el));
  return TyInfo::makeTuple(std::move(elems));
}

TyInfo Sema::annotateCast(Expr &e) {
  if (e.lhs)
    annotateExpr(*e.lhs);
  if (e.asType)
    return resolveType(*e.asType);
  return TyInfo::makeInteger();
}

//===----------------------------------------------------------------------===//
// Setter marking
//===----------------------------------------------------------------------===//

void Sema::markSetter(Expr &e) {
  switch (e.kind) {
  case ExprKind::Call:
    e.isSetter = true;
    break;
  case ExprKind::Slice:
    if (e.lhs)
      markSetter(*e.lhs);
    break;
  case ExprKind::Field:
    if (e.lhs)
      markSetter(*e.lhs);
    break;
  case ExprKind::Tuple:
    for (auto &el : e.elements)
      markSetter(*el);
    break;
  default:
    break;
  }
}

} // namespace aslkit
