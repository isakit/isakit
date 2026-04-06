//===- Sema.cpp - ASL type checker implementation -------------------------===//

#include "aslkit/Sema/Sema.h"
#include "aslkit/Sema/TypeAlgebra.h"
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <optional>
#include <string>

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

bool Sema::error(SourceLocation loc, const std::string &msg) {
  return error(loc, msg.c_str());
}

//===----------------------------------------------------------------------===//
// Type validation helpers
//===----------------------------------------------------------------------===//

const TyInfo &Sema::resolveStructure(const TyInfo &ty) {
  if (ty.kind == TyKind::Named) {
    if (const TyInfo *resolved = env.lookupType(ty.name))
      return *resolved;
  }
  return ty;
}

bool Sema::isIntegerLike(const TyInfo &ty) {
  return resolveStructure(ty).isInteger();
}

bool Sema::isBitsLike(const TyInfo &ty) {
  return resolveStructure(ty).isBitvector();
}

bool Sema::isBoolLike(const TyInfo &ty) {
  return resolveStructure(ty).isBoolean();
}

TyInfo Sema::resolveWithParams(const TyInfo &ty) {
  TyInfo result = ty;
  // Re-evaluate dynamic bitvector width with current env (parameters in scope).
  if (result.isBitvector() && result.width < 0 && result.widthExpr) {
    auto w = evalInt(env, *result.widthExpr);
    if (w)
      result.width = *w;
  }
  // Re-evaluate parameterized integer types.
  if (result.isInteger() &&
      result.constraintKind == ConstraintKind::Parameterized &&
      !result.paramName.empty()) {
    if (const TyInfo *paramTy = env.lookupVar(result.paramName)) {
      if (paramTy->constraintKind == ConstraintKind::WellConstrained)
        result = *paramTy;
    }
  }
  // Recursively resolve tuple elements.
  if (result.kind == TyKind::Tuple) {
    for (auto &elem : result.elements)
      elem = resolveWithParams(elem);
  }
  return result;
}


//===----------------------------------------------------------------------===//
// Phase 1: Build global environment
//===----------------------------------------------------------------------===//

TyInfo Sema::resolveType(Type &astTy) {
  switch (astTy.kind) {
  case TypeKind::Integer: {
    // Pending-constrained: integer{} — constraints inferred from initializer.
    if (astTy.pendingConstraint) {
      TyInfo t{TyKind::Integer};
      t.constraintKind = ConstraintKind::PendingConstrained;
      return t;
    }
    if (astTy.constraints.empty())
      return TyInfo::makeInteger();
    // Try to evaluate each constraint to a concrete value. Constraints that
    // can't be evaluated (symbolic expressions) are skipped rather than
    // causing the entire type to lose constraint information.
    std::vector<IntConstraint> cs;
    for (auto &c : astTy.constraints) {
      if (!c.lo)
        continue;
      auto lo = tryEvalConstant(*c.lo);
      if (!lo)
        continue;
      if (c.hi) {
        auto hi = tryEvalConstant(*c.hi);
        if (!hi)
          continue;
        cs.push_back(IntConstraint::range(*lo, *hi));
      } else {
        cs.push_back(IntConstraint::exact(*lo));
      }
    }
    if (cs.empty())
      return TyInfo::makeInteger();
    return TyInfo::makeConstrainedInteger(normalizeConstraints(std::move(cs)));
  }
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
    if (astTy.width) {
      auto v = tryEvalConstant(*astTy.width);
      if (v)
        w = *v;
    }
    TyInfo ty = TyInfo::makeBits(w);
    ty.widthExpr = astTy.width.get();
    return ty;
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
  case TypeKind::Array: {
    TyInfo t{TyKind::Array};
    if (astTy.elementType) {
      // Store element type in elements[0].
      t.elements.push_back(resolveType(*astTy.elementType));
    }
    return t;
  }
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

      // Register enum values, checking for conflicts.
      if (ty.kind == TyKind::Enum) {
        for (auto &val : ty.fieldNames) {
          // Conflict with a non-enum identifier (var, constant, type).
          if (env.lookupVar(val))
            error(decl.loc,
                  "enum label '" + val + "' conflicts with existing identifier");
          env.addEnumValue(val, decl.name);
        }
      }

      // Check for duplicate record/exception field names.
      if (ty.kind == TyKind::Record || ty.kind == TyKind::Exception) {
        for (size_t i = 0; i < ty.fieldNames.size(); i++)
          for (size_t j = i + 1; j < ty.fieldNames.size(); j++)
            if (ty.fieldNames[i] == ty.fieldNames[j])
              error(decl.loc, "duplicate field '" + ty.fieldNames[i] +
                                  "' in type declaration");
      }

      // Register record/exception field info under the type name
      if (ty.kind == TyKind::Record || ty.kind == TyKind::Exception) {
        // Also register as a named type for lookups
        env.addType(decl.name, ty);
      }
    }
    // Record subtype relation.
    if (!decl.subtypeName.empty())
      env.addSubtype(decl.name, decl.subtypeName);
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
      sig.returnTypeAST = decl.returnType.get();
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
    else if (decl.varInit && decl.varInit->kind == ExprKind::Record &&
             !decl.varInit->name.empty())
      ty = TyInfo::makeNamed(decl.varInit->name);
    env.addGlobal(decl.name, ty);
    // Store immutable expression for let/constant bindings.
    if ((decl.kind == DeclKind::GlobalConst || decl.kind == DeclKind::GlobalLet ||
         decl.kind == DeclKind::Config) &&
        decl.varInit)
      env.addImmutableExpr(decl.name, decl.varInit.get());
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
    // Check getter body (returns the accessor type).
    env.pushScope();
    for (auto &p : decl.typeParams)
      env.addLocal(p.name, TyInfo::makeParamInteger(p.name));
    for (auto &a : decl.funcArgs) {
      TyInfo argTy = a.type ? resolveType(*a.type) : TyInfo::makeInteger();
      env.addLocal(a.name, argTy);
    }
    if (decl.accessorType) {
      TyInfo accTy = resolveType(*decl.accessorType);
      currentReturnType = accTy;
      hasCurrentReturnType = true;
      env.addLocal(decl.accessorVar, accTy);
    } else {
      hasCurrentReturnType = false;
    }
    checkStmtList(decl.getterBody);
    // Check setter body (no return value).
    hasCurrentReturnType = false;
    checkStmtList(decl.setterBody);
    env.popScope();
    hasCurrentReturnType = false;
    return true;
  }

  return true;
}

bool Sema::checkFunc(Decl &decl) {
  env.pushScope();

  // Add type parameters first so they're in scope for return type resolution.
  // Also add as local immutable with nullptr to shadow any global constants
  // with the same name (e.g., constant N = 15 must not leak into func Len{N}).
  for (auto &p : decl.typeParams) {
    env.addLocal(p.name, TyInfo::makeParamInteger(p.name));
    env.addImmutableExpr(p.name, nullptr);
  }

  // Track return type for return statement validation.
  // Resolve with type params in scope so constraints like integer{N} work.
  if (decl.returnType) {
    currentReturnType = resolveType(*decl.returnType);
    hasCurrentReturnType = true;
  } else {
    hasCurrentReturnType = false;
  }

  // Add function arguments.
  for (auto &a : decl.funcArgs) {
    TyInfo argTy = a.type ? resolveType(*a.type) : TyInfo::makeInteger();
    env.addLocal(a.name, argTy);
  }

  checkStmtList(decl.body);
  env.popScope();
  hasCurrentReturnType = false;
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
    if (s.cond) {
      TyInfo condTy = annotateExpr(*s.cond);
      if (!isBoolLike(condTy))
        error(s.cond->loc, "while condition must be boolean");
    }
    checkStmtList(s.loopBody);
    return true;

  case StmtKind::Repeat:
    checkStmtList(s.loopBody);
    if (s.cond) {
      TyInfo condTy = annotateExpr(*s.cond);
      if (!isBoolLike(condTy))
        error(s.cond->loc, "until condition must be boolean");
    }
    return true;

  case StmtKind::Return:
    if (s.init) {
      TyInfo retTy = annotateExpr(*s.init);
      if (!hasCurrentReturnType) {
        // Procedure/setter returning a value.
        error(s.loc, "procedure cannot return a value");
      } else {
        // Validate return value type against declared return type.
        const TyInfo &rt = resolveStructure(retTy);
        const TyInfo &ct = resolveStructure(currentReturnType);
        bool dynWidth = rt.isBitvector() && ct.isBitvector() &&
                        (rt.effectiveWidth() < 0 || ct.effectiveWidth() < 0);
        if (!dynWidth && !typeSatisfies(env, retTy, currentReturnType))
          error(s.loc, "return type does not satisfy declared return type");
      }
    }
    return true;

  case StmtKind::Assert:
    if (s.cond) {
      TyInfo condTy = annotateExpr(*s.cond);
      if (!isBoolLike(condTy))
        error(s.cond->loc, "assert expression must be boolean");
    }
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
  TyInfo rhsTy;
  if (s.rhs)
    rhsTy = annotateExpr(*s.rhs);

  if (s.lhs) {
    annotateExpr(*s.lhs);
    markSetter(*s.lhs);
  }
  return true;
}

bool Sema::checkLocalDecl(Stmt &s) {
  // Parameter elision: if the initializer is a call with fewer explicit params
  // than the function expects, and the declared type provides the missing
  // width, fill in the elided parameter before annotating.
  // Example: var x : bits(32) = Zeros{}; → elided param is 32.
  if (s.init && s.type && s.init->kind == ExprKind::Call) {
    FuncSig *sig = env.lookupFunc(s.init->callee);
    if (sig && !sig->typeParamNames.empty() &&
        s.init->params.size() < sig->typeParamNames.size()) {
      TyInfo declTy = resolveType(*s.type);
      const TyInfo &dt = resolveStructure(declTy);
      // If declared type is bitvector and return type is bitvector with a
      // parameter, fill in the width as the elided parameter.
      if (dt.isBitvector() && sig->hasReturn &&
          sig->returnType.isBitvector()) {
        int64_t w = dt.effectiveWidth();
        if (w > 0 && s.init->params.empty()) {
          // Insert the elided parameter.
          auto param = std::make_unique<Expr>(ExprKind::IntLit,
                                              s.init->loc);
          param->litValue = std::to_string(w);
          s.init->params.push_back(std::move(param));
        }
      }
    }
  }

  TyInfo initTy;
  bool hasInit = false;

  if (s.init) {
    initTy = annotateExpr(*s.init);
    hasInit = true;
  }

  TyInfo declTy;
  bool hasType = false;
  if (s.type) {
    declTy = resolveType(*s.type);
    hasType = true;
  }

  // If both type annotation and initializer are present, validate compatibility.
  // Skip the check when:
  // - Declared type is pending-constrained (constraints from initializer).
  // - Initializer type has an unresolvable dynamic width (e.g., unknown
  //   function return), since we can't prove incompatibility.
  if (hasType && hasInit) {
    const TyInfo &dt = resolveStructure(declTy);
    bool skip = false;
    // Pending-constrained integers (integer{}) inherit constraints from
    // the initializer — any integer satisfies them.
    if (dt.isInteger() &&
        dt.constraintKind == ConstraintKind::PendingConstrained)
      skip = true;
    // Dynamic bitvector width: parameter substitution may not have fully
    // resolved the width. Accept until the symbolic evaluator (Phase 5.2)
    // can prove incompatibility.
    const TyInfo &it = resolveStructure(initTy);
    if (it.isBitvector() && dt.isBitvector() && it.effectiveWidth() < 0)
      skip = true;
    if (!skip && !typeSatisfies(env, initTy, declTy))
      error(s.loc, "initializer type does not satisfy declared type");
  }

  TyInfo ty = hasType ? declTy : initTy;

  if (!s.name.empty()) {
    env.addLocal(s.name, ty);
    // Store immutable expression for let/constant bindings.
    if ((s.kind == StmtKind::LetDecl || s.kind == StmtKind::ConstDecl) &&
        s.init)
      env.addImmutableExpr(s.name, s.init.get());
  }
  // Tuple destructuring: assign each element's type, not the whole tuple.
  if (!s.declNames.empty() && ty.kind == TyKind::Tuple) {
    for (size_t i = 0; i < s.declNames.size(); i++) {
      if (s.declNames[i] != "-" && i < ty.elements.size())
        env.addLocal(s.declNames[i], ty.elements[i]);
    }
  } else {
    for (auto &dn : s.declNames) {
      if (dn != "-")
        env.addLocal(dn, ty);
    }
  }
  return true;
}

bool Sema::checkIf(Stmt &s) {
  if (s.cond) {
    TyInfo condTy = annotateExpr(*s.cond);
    if (!isBoolLike(condTy))
      error(s.cond->loc, "if condition must be boolean");
  }
  checkStmtList(s.thenBody);
  checkStmtList(s.elseBody);
  return true;
}

bool Sema::checkFor(Stmt &s) {
  env.pushScope();
  env.addLocal(s.forVar, TyInfo::makeInteger());
  if (s.forStart) {
    TyInfo ty = annotateExpr(*s.forStart);
    if (!isIntegerLike(ty))
      error(s.forStart->loc, "for-loop start must be integer");
  }
  if (s.forEnd) {
    TyInfo ty = annotateExpr(*s.forEnd);
    if (!isIntegerLike(ty))
      error(s.forEnd->loc, "for-loop end must be integer");
  }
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

  case ExprKind::ArrayAccess: {
    TyInfo baseTy;
    if (e.lhs)
      baseTy = annotateExpr(*e.lhs);
    if (e.rhs)
      annotateExpr(*e.rhs);
    // Extract the element type from the base.
    const TyInfo &bt = resolveStructure(baseTy);
    if (bt.kind == TyKind::Array && !bt.elements.empty())
      ty = bt.elements[0];
    else if (bt.kind == TyKind::Tuple && !bt.elements.empty())
      ty = bt.elements[0];
    else
      ty = TyInfo::makeInteger();
  }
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
    if (e.lhs) {
      TyInfo lhsTy = annotateExpr(*e.lhs);
      if (!isBitsLike(lhsTy))
        error(e.lhs->loc, "expected bitvector for mask comparison");
    }
    ty = TyInfo::makeBoolean();
    break;
  }

  e.ty = env.alloc(ty);
  return ty;
}

TyInfo Sema::annotateLiteral(Expr &e) {
  switch (e.kind) {
  case ExprKind::IntLit: {
    // Integer literals have singleton constrained type: integer{N}.
    auto val = tryEvalConstant(e);
    if (val)
      return TyInfo::makeConstrainedInteger({IntConstraint::exact(*val)});
    return TyInfo::makeInteger();
  }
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

/// Helper: propagate integer constraints through a binary operation.
static TyInfo integerBinopResult(BinaryOp op, const TyInfo &lt, const TyInfo &rt) {
  if (lt.constraintKind == ConstraintKind::WellConstrained &&
      rt.constraintKind == ConstraintKind::WellConstrained) {
    auto cs = constraintBinopFull(op, lt.constraints, rt.constraints);
    if (!cs.empty())
      return TyInfo::makeConstrainedInteger(std::move(cs));
  }
  return TyInfo::makeInteger();
}

TyInfo Sema::annotateBinop(Expr &e) {
  TyInfo lhsTy, rhsTy;
  if (e.lhs)
    lhsTy = annotateExpr(*e.lhs);
  if (e.rhs)
    rhsTy = annotateExpr(*e.rhs);

  const TyInfo &lt = resolveStructure(lhsTy);
  const TyInfo &rt = resolveStructure(rhsTy);

  switch (e.binaryOp) {
  // Boolean operators: both operands must be boolean.
  case BinaryOp::BoolAnd:
  case BinaryOp::BoolOr:
  case BinaryOp::Implies:
  case BinaryOp::Iff:
    if (!lt.isBoolean() && e.lhs)
      error(e.lhs->loc, "expected boolean operand");
    if (!rt.isBoolean() && e.rhs)
      error(e.rhs->loc, "expected boolean operand");
    return TyInfo::makeBoolean();

  case BinaryOp::In:
    return TyInfo::makeBoolean();

  // Equality/inequality: any comparable type pair.
  case BinaryOp::Eq:
  case BinaryOp::Ne:
    return TyInfo::makeBoolean();

  // Ordering: both integer or both real.
  case BinaryOp::Lt:
  case BinaryOp::Le:
  case BinaryOp::Gt:
  case BinaryOp::Ge:
    if (lt.isInteger() || lt.kind == TyKind::Real)
      return TyInfo::makeBoolean();
    error(e.loc, "expected integer or real operands for comparison");
    return TyInfo::makeBoolean();

  // Bitwise: both bitvectors of same width.
  case BinaryOp::And:
  case BinaryOp::Or:
  case BinaryOp::Xor:
    if (lt.isBitvector() && rt.isBitvector())
      return lhsTy;
    if (lt.isBitvector())
      return lhsTy;
    if (rt.isBitvector())
      return rhsTy;
    error(e.loc, "expected bitvector operands for AND/OR/XOR");
    return lhsTy;

  // Concatenation: both bitvectors, result width is sum.
  case BinaryOp::Concat: {
    int64_t w = -1;
    if (lt.effectiveWidth() >= 0 && rt.effectiveWidth() >= 0)
      w = lt.effectiveWidth() + rt.effectiveWidth();
    return TyInfo::makeBits(w);
  }

  case BinaryOp::Append:
    return TyInfo::makeBits(-1);

  // Add/Sub: bits+bits, bits+int, int+int, real+real.
  case BinaryOp::Add:
  case BinaryOp::Sub:
    if (lt.isBitvector() && rt.isBitvector())
      return lhsTy;
    if (lt.isBitvector() && rt.isInteger())
      return lhsTy;
    if (lt.isInteger() && rt.isBitvector())
      return rhsTy;
    if (lt.isInteger() && rt.isInteger())
      return integerBinopResult(e.binaryOp, lt, rt);
    if (lt.kind == TyKind::Real && rt.kind == TyKind::Real)
      return TyInfo::makeReal();
    return TyInfo::makeInteger();

  // Mul: int*int, real*real, real*int, int*real.
  case BinaryOp::Mul:
    if (lt.isInteger() && rt.isInteger())
      return integerBinopResult(BinaryOp::Mul, lt, rt);
    if (lt.kind == TyKind::Real || rt.kind == TyKind::Real)
      return TyInfo::makeReal();
    return TyInfo::makeInteger();

  // Div (exact) / DivRM (truncating): int/int or real/real.
  case BinaryOp::Div:
    if (lt.isInteger() && rt.isInteger())
      return integerBinopResult(BinaryOp::Div, lt, rt);
    if (lt.kind == TyKind::Real && rt.kind == TyKind::Real)
      return TyInfo::makeReal();
    error(e.loc, "invalid operand types for DIV");
    return TyInfo::makeInteger();

  case BinaryOp::DivRM:
    if (lt.isInteger() && rt.isInteger())
      return integerBinopResult(BinaryOp::DivRM, lt, rt);
    return TyInfo::makeInteger();

  // Mod: int % int.
  case BinaryOp::Mod:
    if (lt.isInteger() && rt.isInteger())
      return integerBinopResult(BinaryOp::Mod, lt, rt);
    return TyInfo::makeInteger();

  // Exp: int^int or real^int.
  case BinaryOp::Exp:
    if (lt.isInteger() && rt.isInteger())
      return integerBinopResult(BinaryOp::Exp, lt, rt);
    if (lt.kind == TyKind::Real && rt.isInteger())
      return TyInfo::makeReal();
    return TyInfo::makeInteger();

  // Shifts: int << int or int >> int.
  case BinaryOp::Shl:
  case BinaryOp::Shr:
    if (lt.isInteger() && rt.isInteger())
      return integerBinopResult(e.binaryOp, lt, rt);
    return TyInfo::makeInteger();
  }

  return TyInfo::makeInteger();
}

TyInfo Sema::annotateUnop(Expr &e) {
  TyInfo operandTy;
  if (e.operand)
    operandTy = annotateExpr(*e.operand);

  const TyInfo &ot = resolveStructure(operandTy);

  switch (e.unaryOp) {
  case UnaryOp::BoolNot:
    if (!ot.isBoolean() && e.operand)
      error(e.operand->loc, "expected boolean operand for !");
    return TyInfo::makeBoolean();

  case UnaryOp::Not:
    if (!ot.isBitvector() && e.operand)
      error(e.operand->loc, "expected bitvector operand for NOT");
    return operandTy;

  case UnaryOp::Neg:
    if (ot.isInteger()) {
      // Negate constraints: Exact(v) → Exact(-v), Range(lo,hi) → Range(-hi,-lo).
      if (ot.constraintKind == ConstraintKind::WellConstrained) {
        std::vector<IntConstraint> cs;
        for (auto &c : ot.constraints) {
          if (c.isExact())
            cs.push_back(IntConstraint::exact(-c.lo));
          else
            cs.push_back(IntConstraint::range(-c.hi, -c.lo));
        }
        return TyInfo::makeConstrainedInteger(normalizeConstraints(std::move(cs)));
      }
      return TyInfo::makeInteger();
    }
    if (ot.kind == TyKind::Real)
      return TyInfo::makeReal();
    if (e.operand)
      error(e.operand->loc, "expected integer or real operand for negation");
    return TyInfo::makeInteger();
  }
  return TyInfo::makeInteger();
}

TyInfo Sema::annotateCall(Expr &e) {
  // Annotate type parameters.
  for (auto &p : e.params)
    annotateExpr(*p);
  // Annotate arguments.
  for (auto &a : e.args)
    annotateExpr(*a);

  // Look up the function signature. For overloaded functions, pick the
  // candidate whose argument count matches (simple overload resolution).
  FuncSig *sig = nullptr;
  auto candidates = env.lookupFuncAll(e.callee);
  if (candidates.empty()) {
    // Check if it's a type constructor or enum.
    if (env.lookupType(e.callee))
      return TyInfo::makeNamed(e.callee);
    return TyInfo::makeInteger();
  }
  // Overload resolution: pick the candidate whose argument types match.
  for (auto *c : candidates) {
    if (c->args.size() != e.args.size())
      continue;
    bool match = true;
    for (size_t i = 0; i < c->args.size() && i < e.args.size(); i++) {
      if (!e.args[i]->ty)
        continue;
      const TyInfo &callerArg = resolveStructure(*e.args[i]->ty);
      const TyInfo &calleeArg = resolveStructure(c->args[i].second);
      // Check structural compatibility (same kind).
      if (callerArg.kind != calleeArg.kind &&
          !(callerArg.isBitvector() && calleeArg.isBitvector())) {
        match = false;
        break;
      }
    }
    if (match) {
      sig = c;
      break;
    }
  }
  if (!sig) {
    // Fall back to first candidate with matching arg count.
    for (auto *c : candidates) {
      if (c->args.size() == e.args.size()) {
        sig = c;
        break;
      }
    }
  }
  if (!sig)
    sig = candidates[0];

  if (!sig->hasReturn)
    return TyInfo::makeInteger();

  TyInfo retTy = sig->returnType;

  // Substitute type parameters into the return type.
  // Bind explicit parameters (e.g., Zeros{32}() → N=32), then re-evaluate
  // the return type with parameters in scope.
  if (!sig->typeParamNames.empty()) {
    env.pushScope();

    // 1. Explicit type parameters.
    // Evaluate param expressions BEFORE binding to avoid self-referential
    // lookups (e.g., Foo{A, N-N DIV 2}() where N is also a param name).
    for (size_t i = 0; i < sig->typeParamNames.size() && i < e.params.size();
         i++) {
      auto val = tryEvalConstant(*e.params[i]);
      env.addImmutableExpr(sig->typeParamNames[i], e.params[i].get());
      if (val)
        env.addLocal(sig->typeParamNames[i],
                     TyInfo::makeConstrainedInteger(
                         {IntConstraint::exact(*val)}));
      else
        env.addLocal(sig->typeParamNames[i], TyInfo::makeInteger());
    }

    // 2. Deduce unbound parameters from argument types (V1 parameter
    // elision: UInt(x) where x:bits(3) deduces N=3 from bits(N) arg).
    for (size_t i = 0; i < sig->args.size() && i < e.args.size(); i++) {
      const TyInfo &calleeArg = sig->args[i].second;
      if (!calleeArg.isBitvector() || !calleeArg.widthExpr)
        continue;
      if (calleeArg.widthExpr->kind != ExprKind::Ident)
        continue;
      const std::string &paramName = calleeArg.widthExpr->name;
      // Only for declared type params not yet bound.
      bool isParam = false;
      for (const auto &tp : sig->typeParamNames)
        if (tp == paramName) { isParam = true; break; }
      if (!isParam || env.lookupImmutableExpr(paramName))
        continue;
      // Extract width from caller argument type.
      if (!e.args[i]->ty)
        continue;
      const TyInfo &callerArg = resolveStructure(*e.args[i]->ty);
      int64_t w = callerArg.effectiveWidth();
      if (w <= 0)
        continue;
      auto *synth = new Expr(ExprKind::IntLit, e.args[i]->loc);
      synth->litValue = std::to_string(w);
      env.addImmutableExpr(paramName, synth);
      env.addLocal(paramName,
                   TyInfo::makeConstrainedInteger(
                       {IntConstraint::exact(w)}));
    }

    // 3. Re-resolve the return type with parameters in scope.
    // Use the original AST type if available — this allows constraint
    // expressions like integer{0..(2^N)-1} to be evaluated with N bound.
    if (sig->returnTypeAST)
      retTy = resolveType(*const_cast<Type *>(sig->returnTypeAST));
    else
      retTy = resolveWithParams(retTy);

    env.popScope();
  }

  return retTy;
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

  // Single-element slice of a bitvector returns a bit.
  if (e.slices.size() == 1 && e.slices[0].kind == Slice::Single)
    return TyInfo::makeBit();

  // Range/width slice: try to compute width statically via evalInt.
  if (e.slices.size() == 1) {
    auto &s = e.slices[0];
    if (s.kind == Slice::Range && s.lo && s.hi) {
      auto hi = tryEvalConstant(*s.lo); // lo in AST is the first (upper) expr
      auto lo = tryEvalConstant(*s.hi);
      if (hi && lo)
        return TyInfo::makeBits(*hi - *lo + 1);
    }
    if (s.kind == Slice::PlusWidth && s.hi) {
      auto w = tryEvalConstant(*s.hi);
      if (w)
        return TyInfo::makeBits(*w);
    }
    if (s.kind == Slice::StarWidth && s.hi) {
      auto w = tryEvalConstant(*s.hi);
      if (w)
        return TyInfo::makeBits(*w);
    }
  }

  return TyInfo::makeBits(-1);
}

TyInfo Sema::annotateField(Expr &e) {
  TyInfo baseTy;
  if (e.lhs)
    baseTy = annotateExpr(*e.lhs);

  const TyInfo &bt = resolveStructure(baseTy);

  // Multi-field access: x.(field1, field2, ...) — returns a bitvector.
  if (!e.fieldNames.empty())
    return TyInfo::makeBits(-1);

  // Record/exception: look up field by name.
  if (bt.kind == TyKind::Record || bt.kind == TyKind::Exception) {
    for (size_t i = 0; i < bt.fieldNames.size(); i++) {
      if (bt.fieldNames[i] == e.fieldName)
        return bt.elements[i];
    }
    // Don't error — field might come from a supertype or bitfield we
    // don't track yet.
    return TyInfo::makeInteger();
  }

  // Bitvector field access (bitfield) returns a bitvector.
  if (bt.isBitvector())
    return TyInfo::makeBits(-1);

  // Tuple field access: item0, item1, ...
  if (bt.kind == TyKind::Tuple && e.fieldName.substr(0, 4) == "item") {
    size_t idx = std::stoul(e.fieldName.substr(4));
    if (idx < bt.elements.size())
      return bt.elements[idx];
    error(e.loc, "tuple index out of range");
    return TyInfo::makeInteger();
  }

  // Named type that couldn't be resolved — don't error, may be resolved later.
  if (baseTy.isNamed())
    return TyInfo::makeInteger();

  return TyInfo::makeInteger();
}

TyInfo Sema::annotateConditional(Expr &e) {
  if (e.cond) {
    TyInfo condTy = annotateExpr(*e.cond);
    if (!isBoolLike(condTy))
      error(e.cond->loc, "condition must be boolean");
  }
  TyInfo thenTy, elseTy;
  if (e.thenExpr)
    thenTy = annotateExpr(*e.thenExpr);
  if (e.elseExpr)
    elseTy = annotateExpr(*e.elseExpr);
  // Compute lowest common ancestor of the two branch types.
  if (e.thenExpr && e.elseExpr) {
    auto lca = lowestCommonAncestor(env, thenTy, elseTy);
    if (lca)
      return *lca;
  }
  return thenTy;
}

TyInfo Sema::annotateTuple(Expr &e) {
  std::vector<TyInfo> elems;
  for (auto &el : e.elements)
    elems.push_back(annotateExpr(*el));
  return TyInfo::makeTuple(std::move(elems));
}

TyInfo Sema::annotateCast(Expr &e) {
  TyInfo exprTy;
  if (e.lhs)
    exprTy = annotateExpr(*e.lhs);
  if (!e.asType)
    return TyInfo::makeInteger();

  TyInfo targetTy = resolveType(*e.asType);

  return targetTy;
}

//===----------------------------------------------------------------------===//
// Setter marking
//===----------------------------------------------------------------------===//

//===----------------------------------------------------------------------===//
// Static expression evaluation
//===----------------------------------------------------------------------===//

std::optional<int64_t> Sema::tryEvalConstant(const Expr &e) {
  return evalInt(env, e);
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
