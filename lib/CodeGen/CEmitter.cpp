//===- CEmitter.cpp - ASL to C code emitter -------------------------------===//

#include "aslkit/CodeGen/CEmitter.h"
#include <cassert>
#include <cstdarg>
#include <cstring>

namespace aslkit {

CEmitter::CEmitter(Env &env, std::FILE *out) : env(env), out(out) {}

void CEmitter::emit(const char *fmt, ...) {
  for (int i = 0; i < indentLevel; i++)
    std::fprintf(out, "    ");
  va_list args;
  va_start(args, fmt);
  std::vfprintf(out, fmt, args);
  va_end(args);
}

void CEmitter::indent() { indentLevel++; }
void CEmitter::dedent() { indentLevel--; }

std::string CEmitter::freshTmp() {
  return "_t" + std::to_string(tmpCounter++);
}

bool CEmitter::isIntegerTy(TyInfo *ty) {
  return ty && ty->isInteger();
}

bool CEmitter::isBvTy(TyInfo *ty) {
  return ty && ty->isBitvector();
}

bool CEmitter::isBoolTy(TyInfo *ty) {
  return ty && ty->isBoolean();
}

std::string CEmitter::cTypeName(TyInfo *ty) {
  if (!ty)
    return "bv_t";
  switch (ty->kind) {
  case TyKind::Integer:
    return "int64_t";
  case TyKind::Boolean:
    return "bool";
  case TyKind::Bits:
  case TyKind::Bit:
    return "bv_t";
  case TyKind::Real:
    return "double";
  case TyKind::String:
    return "const char *";
  default:
    return "bv_t";
  }
}

//===----------------------------------------------------------------------===//
// Specification / Declaration
//===----------------------------------------------------------------------===//

void CEmitter::emitSpecification(Specification &spec) {
  std::fprintf(out, "#include \"aslrt.h\"\n\n");

  // Forward declarations
  for (auto &decl : spec.decls) {
    if (decl->kind == DeclKind::Func) {
      FuncSig *sig = env.lookupFunc(decl->name);
      if (!sig)
        continue;
      std::string retTy = sig->hasReturn ? cTypeName(&sig->returnType) : "void";
      std::fprintf(out, "%s %s(aslrt_state_t *s", retTy.c_str(),
                   decl->name.c_str());
      for (auto &tp : decl->typeParams)
        std::fprintf(out, ", int64_t %s", tp.name.c_str());
      for (auto &a : sig->args)
        std::fprintf(out, ", %s %s", cTypeName(&const_cast<TyInfo &>(a.second)).c_str(),
                     a.first.c_str());
      std::fprintf(out, ");\n");
    }
  }
  std::fprintf(out, "\n");

  for (auto &decl : spec.decls)
    emitDecl(*decl);
}

void CEmitter::emitDecl(Decl &decl) {
  switch (decl.kind) {
  case DeclKind::Func:
    emitFunc(decl);
    break;
  default:
    break;
  }
}

void CEmitter::emitFunc(Decl &decl) {
  FuncSig *sig = env.lookupFunc(decl.name);
  if (!sig)
    return;

  std::string retTy = sig->hasReturn ? cTypeName(&sig->returnType) : "void";
  std::fprintf(out, "%s %s(aslrt_state_t *s", retTy.c_str(),
               decl.name.c_str());
  for (auto &tp : decl.typeParams)
    std::fprintf(out, ", int64_t %s", tp.name.c_str());
  for (auto &a : sig->args)
    std::fprintf(out, ", %s %s", cTypeName(&const_cast<TyInfo &>(a.second)).c_str(),
                 a.first.c_str());
  std::fprintf(out, ") {\n");

  indent();
  emitStmtList(decl.body);
  dedent();

  std::fprintf(out, "}\n\n");
}

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

void CEmitter::emitStmtList(std::vector<StmtPtr> &stmts) {
  for (auto &s : stmts)
    emitStmt(*s);
}

void CEmitter::emitStmt(Stmt &s) {
  switch (s.kind) {
  case StmtKind::Assign:
    emitAssign(s);
    break;
  case StmtKind::VarDecl:
  case StmtKind::ConstDecl:
  case StmtKind::LetDecl:
    emitLocalDecl(s);
    break;
  case StmtKind::If:
    emitIf(s);
    break;
  case StmtKind::For:
    emitFor(s);
    break;
  case StmtKind::Case:
    emitCase(s);
    break;
  case StmtKind::While:
    emit("while (%s) {\n", s.cond ? emitExpr(*s.cond).c_str() : "1");
    indent();
    emitStmtList(s.loopBody);
    dedent();
    emit("}\n");
    break;
  case StmtKind::Repeat:
    emit("do {\n");
    indent();
    emitStmtList(s.loopBody);
    dedent();
    emit("} while (!(%s));\n", s.cond ? emitExpr(*s.cond).c_str() : "0");
    break;
  case StmtKind::Return:
    emitReturn(s);
    break;
  case StmtKind::Assert:
    emit("assert(%s);\n", s.cond ? emitExpr(*s.cond).c_str() : "1");
    break;
  case StmtKind::Call:
    if (s.init)
      emit("%s;\n", emitExpr(*s.init).c_str());
    break;
  case StmtKind::Pass:
    emit("/* pass */;\n");
    break;
  case StmtKind::Unreachable:
    emit("__builtin_unreachable();\n");
    break;
  case StmtKind::Throw:
    emit("/* throw */ abort();\n");
    break;
  case StmtKind::Try:
    emit("/* try */ {\n");
    indent();
    emitStmtList(s.tryBody);
    dedent();
    emit("}\n");
    break;
  case StmtKind::Print:
    emit("/* print */;\n");
    break;
  case StmtKind::Pragma:
    break;
  }
}

void CEmitter::emitAssign(Stmt &s) {
  if (!s.lhs || !s.rhs)
    return;

  std::string rhs = emitExpr(*s.rhs);

  // Tuple destructuring: (a, -, b) = expr
  if (s.lhs->kind == ExprKind::Tuple) {
    std::string tmp = freshTmp();
    emit("/* tuple assign */\n");
    // The RHS must be a call returning a struct; emit it to a temp
    // Determine the RHS call to get the struct type
    // For AddWithCarry, the return type is asl_add_with_carry_t
    emit("asl_add_with_carry_t %s = %s;\n", tmp.c_str(), rhs.c_str());
    int idx = 0;
    const char *memberNames[] = {"result", "nzcv"};
    for (auto &el : s.lhs->elements) {
      if (el->kind == ExprKind::Ident && el->name == "-") {
        idx++;
        continue;
      }
      const char *member = (idx < 2) ? memberNames[idx] : "result";
      if (el->isSetter) {
        emitSetterCall(*el, std::string(tmp) + "." + member);
      } else {
        std::string lhsStr = emitExpr(*el);
        emit("%s = %s.%s;\n", lhsStr.c_str(), tmp.c_str(), member);
      }
      idx++;
    }
    return;
  }

  // Setter call on LHS
  if (s.lhs->isSetter) {
    emitSetterCall(*s.lhs, rhs);
    return;
  }

  // Simple assignment
  std::string lhs = emitExpr(*s.lhs);

  // Slice assignment: x[hi:lo] = val
  if (s.lhs->kind == ExprKind::Slice && s.lhs->lhs) {
    std::string base = emitExpr(*s.lhs->lhs);
    if (s.lhs->slices.size() == 1) {
      auto &sl = s.lhs->slices[0];
      if (sl.kind == Slice::Range && sl.lo && sl.hi) {
        std::string hi = emitExpr(*sl.lo);
        std::string lo = emitExpr(*sl.hi);
        emit("%s = bv_set_slice(%s, %s, %s, %s);\n", base.c_str(),
             base.c_str(), hi.c_str(), lo.c_str(), rhs.c_str());
        return;
      }
      if (sl.kind == Slice::PlusWidth && sl.lo && sl.hi) {
        std::string start = emitExpr(*sl.lo);
        std::string width = emitExpr(*sl.hi);
        emit("%s = bv_set_slice_width(%s, %s, %s, %s);\n", base.c_str(),
             base.c_str(), start.c_str(), width.c_str(), rhs.c_str());
        return;
      }
      if (sl.kind == Slice::Single && sl.lo) {
        std::string idx = emitExpr(*sl.lo);
        emit("%s = bv_set(%s, %s, bv_get(%s, 0));\n", base.c_str(),
             base.c_str(), idx.c_str(), rhs.c_str());
        return;
      }
    }
  }

  emit("%s = %s;\n", lhs.c_str(), rhs.c_str());
}

void CEmitter::emitLocalDecl(Stmt &s) {
  std::string tyName = "bv_t";

  if (s.type) {
    if (s.type->kind == TypeKind::Integer)
      tyName = "int64_t";
    else if (s.type->kind == TypeKind::Boolean)
      tyName = "bool";
    else
      tyName = "bv_t";
  } else if (s.init) {
    // Infer from init expression
    if (s.init->ty)
      tyName = cTypeName(s.init->ty);
    // Slices always produce bitvectors
    if (s.init->kind == ExprKind::Slice)
      tyName = "bv_t";
  }

  // Multi-var declaration: var a, b : ty;
  if (!s.declNames.empty() && s.declNames[0] != "-") {
    for (auto &name : s.declNames) {
      if (name != "-")
        emit("%s %s;\n", tyName.c_str(), name.c_str());
    }
    return;
  }

  // Tuple destructuring: let (a, -) = expr;
  if (!s.declNames.empty()) {
    if (s.init) {
      std::string tmp = freshTmp();
      std::string initStr = emitExpr(*s.init);
      emit("asl_add_with_carry_t %s = %s;\n", tmp.c_str(), initStr.c_str());
      int idx = 0;
      const char *memberNames[] = {"result", "nzcv"};
      for (auto &name : s.declNames) {
        const char *member = (idx < 2) ? memberNames[idx] : "result";
        if (name != "-")
          emit("%s %s = %s.%s;\n", tyName.c_str(), name.c_str(),
               tmp.c_str(), member);
        idx++;
      }
    }
    return;
  }

  if (s.init) {
    std::string initStr = emitExpr(*s.init);
    emit("%s %s = %s;\n", tyName.c_str(), s.name.c_str(), initStr.c_str());
  } else {
    if (tyName == "bv_t") {
      // Need to know the width; default to 0-initialized
      emit("bv_t %s = bv(0, 0);\n", s.name.c_str());
    } else {
      emit("%s %s = 0;\n", tyName.c_str(), s.name.c_str());
    }
  }
}

void CEmitter::emitIf(Stmt &s) {
  emit("if (%s) {\n", s.cond ? emitExpr(*s.cond).c_str() : "1");
  indent();
  emitStmtList(s.thenBody);
  dedent();
  if (!s.elseBody.empty()) {
    emit("} else {\n");
    indent();
    emitStmtList(s.elseBody);
    dedent();
  }
  emit("}\n");
}

void CEmitter::emitFor(Stmt &s) {
  std::string start = s.forStart ? emitExpr(*s.forStart) : "0";
  std::string end = s.forEnd ? emitExpr(*s.forEnd) : "0";
  if (s.forDown) {
    emit("for (int64_t %s = %s; %s >= %s; %s--) {\n", s.forVar.c_str(),
         start.c_str(), s.forVar.c_str(), end.c_str(), s.forVar.c_str());
  } else {
    emit("for (int64_t %s = %s; %s <= %s; %s++) {\n", s.forVar.c_str(),
         start.c_str(), s.forVar.c_str(), end.c_str(), s.forVar.c_str());
  }
  indent();
  emitStmtList(s.forBody);
  dedent();
  emit("}\n");
}

void CEmitter::emitCase(Stmt &s) {
  std::string scrutinee = s.caseExpr ? emitExpr(*s.caseExpr) : "0";
  bool first = true;
  for (auto &alt : s.alts) {
    std::string cond;
    for (size_t i = 0; i < alt.patterns.size(); i++) {
      std::string pat = emitExpr(*alt.patterns[i]);
      std::string oneTest = scrutinee + " == " + pat;
      if (i == 0)
        cond = oneTest;
      else
        cond += " || " + oneTest;
    }
    emit("%s (%s) {\n", first ? "if" : "} else if", cond.c_str());
    indent();
    emitStmtList(alt.body);
    dedent();
    first = false;
  }
  if (!s.otherwise.empty()) {
    emit("} else {\n");
    indent();
    emitStmtList(s.otherwise);
    dedent();
  }
  if (!first)
    emit("}\n");
}

void CEmitter::emitReturn(Stmt &s) {
  if (s.init) {
    emit("return %s;\n", emitExpr(*s.init).c_str());
  } else {
    emit("return;\n");
  }
}

//===----------------------------------------------------------------------===//
// Setter calls
//===----------------------------------------------------------------------===//

void CEmitter::emitSetterCall(Expr &lhs, const std::string &rhs) {
  if (lhs.kind == ExprKind::Call) {
    // Accessor setter: SP{64}() = val  ->  aslrt_SP_set(s, val)
    // X{datasize}(d) = val  ->  aslrt_X_set(s, d, val)
    std::string name = lhs.callee;
    std::string paramStr;
    for (auto &p : lhs.params)
      paramStr += ", " + emitExpr(*p);
    std::string argStr;
    for (auto &a : lhs.args)
      argStr += ", " + emitExpr(*a);

    // Check for known accessors
    if (name == "SP") {
      emit("aslrt_SP_set(s, %s);\n", rhs.c_str());
    } else if (name == "X") {
      emit("aslrt_X_set(s, %s, %s);\n",
           lhs.args.empty() ? "0" : emitExpr(*lhs.args[0]).c_str(),
           rhs.c_str());
    } else if (name == "Mem") {
      // Mem{size}(addr, accdesc) = val
      std::string sizeParam =
          lhs.params.empty() ? "0" : emitExpr(*lhs.params[0]);
      std::string addr =
          lhs.args.empty() ? "0" : emitExpr(*lhs.args[0]);
      emit("aslrt_Mem_set(s, %s, bv_to_u64(%s), %s);\n", sizeParam.c_str(),
           addr.c_str(), rhs.c_str());
    } else {
      // Generic setter: name_set(s, params..., args..., val)
      emit("%s_set(s%s%s, %s);\n", name.c_str(), paramStr.c_str(),
           argStr.c_str(), rhs.c_str());
    }
    return;
  }

  if (lhs.kind == ExprKind::Field && lhs.lhs) {
    std::string base = emitExpr(*lhs.lhs);
    emit("%s.%s = %s;\n", base.c_str(), lhs.fieldName.c_str(), rhs.c_str());
    return;
  }

  std::string lhsStr = emitExpr(lhs);
  emit("%s = %s;\n", lhsStr.c_str(), rhs.c_str());
}

//===----------------------------------------------------------------------===//
// Expressions
//===----------------------------------------------------------------------===//

std::string CEmitter::emitExpr(Expr &e) {
  switch (e.kind) {
  case ExprKind::IntLit:
  case ExprKind::RealLit:
  case ExprKind::BoolLit:
  case ExprKind::BitvectorLit:
  case ExprKind::MaskLit:
  case ExprKind::StringLit:
    return emitLiteral(e);

  case ExprKind::Ident:
    return e.name;

  case ExprKind::Binary:
    return emitBinop(e);

  case ExprKind::Unary:
    return emitUnop(e);

  case ExprKind::Call:
    return emitCall(e);

  case ExprKind::Slice:
    return emitSlice(e);

  case ExprKind::Field:
    return emitField(e);

  case ExprKind::ArrayAccess:
    if (e.lhs && e.rhs)
      return emitExpr(*e.lhs) + "[" + emitExpr(*e.rhs) + "]";
    return "0";

  case ExprKind::Conditional:
    return "(" + (e.cond ? emitExpr(*e.cond) : "0") + " ? " +
           (e.thenExpr ? emitExpr(*e.thenExpr) : "0") + " : " +
           (e.elseExpr ? emitExpr(*e.elseExpr) : "0") + ")";

  case ExprKind::Tuple:
    // Shouldn't appear in expression position normally
    return "/* tuple */ 0";

  case ExprKind::Paren:
    return "(" + (e.operand ? emitExpr(*e.operand) : "0") + ")";

  case ExprKind::AsCast:
  case ExprKind::AsConstraint:
    return e.lhs ? emitExpr(*e.lhs) : "0";

  case ExprKind::Arbitrary:
    return "0 /* ARBITRARY */";

  case ExprKind::Record:
  case ExprKind::Unknown:
    return "/* record */ ((" + e.name + "){0})";

  case ExprKind::InSet:
    return "/* IN set */ 0";

  case ExprKind::MaskEq:
  case ExprKind::MaskNe:
    return "/* mask cmp */ 0";
  }
  return "0";
}

std::string CEmitter::emitLiteral(Expr &e) {
  switch (e.kind) {
  case ExprKind::IntLit:
    return e.litValue + "LL";

  case ExprKind::RealLit:
    return e.litValue;

  case ExprKind::BoolLit:
    return e.boolValue ? "true" : "false";

  case ExprKind::BitvectorLit: {
    // Count bits and compute value
    uint64_t val = 0;
    int nbits = 0;
    for (char c : e.litValue) {
      if (c == '0' || c == '1') {
        val = (val << 1) | (c - '0');
        nbits++;
      }
    }
    return "bv(" + std::to_string(nbits) + ", 0x" +
           ([&]() {
             char buf[32];
             std::snprintf(buf, sizeof(buf), "%llx",
                           (unsigned long long)val);
             return std::string(buf);
           })() +
           "ULL)";
  }

  case ExprKind::StringLit:
    return e.litValue; // already has quotes

  default:
    return "0";
  }
}

std::string CEmitter::emitBinop(Expr &e) {
  std::string lhs = e.lhs ? emitExpr(*e.lhs) : "0";
  std::string rhs = e.rhs ? emitExpr(*e.rhs) : "0";
  bool lhsBv = isBvTy(e.lhs ? e.lhs->ty : nullptr);
  bool rhsBv = isBvTy(e.rhs ? e.rhs->ty : nullptr);

  switch (e.binaryOp) {
  case BinaryOp::Add:
    if (lhsBv)
      return "bv_add(" + lhs + ", " + rhs + ")";
    return "(" + lhs + " + " + rhs + ")";
  case BinaryOp::Sub:
    if (lhsBv)
      return "bv_sub(" + lhs + ", " + rhs + ")";
    return "(" + lhs + " - " + rhs + ")";
  case BinaryOp::Mul:
    return "(" + lhs + " * " + rhs + ")";
  case BinaryOp::Div:
    return "(" + lhs + " / " + rhs + ")";
  case BinaryOp::DivRM:
    return "(" + lhs + " / " + rhs + ")";
  case BinaryOp::Mod:
    return "(" + lhs + " % " + rhs + ")";
  case BinaryOp::Exp:
    // Integer exponentiation -- emit a helper
    return "asl_pow(" + lhs + ", " + rhs + ")";

  case BinaryOp::Shl:
    if (lhsBv)
      return "asl_LSL(" + lhs + ", " + rhs + ")";
    return "(" + lhs + " << " + rhs + ")";
  case BinaryOp::Shr:
    if (lhsBv)
      return "asl_LSR(" + lhs + ", " + rhs + ")";
    return "(" + lhs + " >> " + rhs + ")";

  case BinaryOp::And:
    if (lhsBv)
      return "bv_and(" + lhs + ", " + rhs + ")";
    return "(" + lhs + " & " + rhs + ")";
  case BinaryOp::Or:
    if (lhsBv)
      return "bv_or(" + lhs + ", " + rhs + ")";
    return "(" + lhs + " | " + rhs + ")";
  case BinaryOp::Xor:
    if (lhsBv)
      return "bv_xor(" + lhs + ", " + rhs + ")";
    return "(" + lhs + " ^ " + rhs + ")";

  case BinaryOp::Eq:
    if (lhsBv || rhsBv)
      return "bv_eq(" + lhs + ", " + rhs + ")";
    return "(" + lhs + " == " + rhs + ")";
  case BinaryOp::Ne:
    if (lhsBv || rhsBv)
      return "!bv_eq(" + lhs + ", " + rhs + ")";
    return "(" + lhs + " != " + rhs + ")";
  case BinaryOp::Lt:
    return "(" + lhs + " < " + rhs + ")";
  case BinaryOp::Le:
    return "(" + lhs + " <= " + rhs + ")";
  case BinaryOp::Gt:
    return "(" + lhs + " > " + rhs + ")";
  case BinaryOp::Ge:
    return "(" + lhs + " >= " + rhs + ")";

  case BinaryOp::BoolAnd:
    return "(" + lhs + " && " + rhs + ")";
  case BinaryOp::BoolOr:
    return "(" + lhs + " || " + rhs + ")";
  case BinaryOp::Implies:
    return "(!(" + lhs + ") || " + rhs + ")";
  case BinaryOp::Iff:
    return "((" + lhs + ") == (" + rhs + "))";

  case BinaryOp::Concat:
    return "bv_concat(" + lhs + ", " + rhs + ")";
  case BinaryOp::Append:
    return "bv_concat(" + lhs + ", " + rhs + ")";

  case BinaryOp::In:
    return "/* IN */ 0";
  }
  return "0";
}

std::string CEmitter::emitUnop(Expr &e) {
  std::string operand = e.operand ? emitExpr(*e.operand) : "0";
  bool opBv = isBvTy(e.operand ? e.operand->ty : nullptr);

  switch (e.unaryOp) {
  case UnaryOp::Neg:
    if (opBv)
      return "bv_sub(bv_zeros(" + operand + ".len), " + operand + ")";
    return "(-" + operand + ")";
  case UnaryOp::Not:
    return "bv_not(" + operand + ")";
  case UnaryOp::BoolNot:
    return "(!" + operand + ")";
  }
  return "0";
}

std::string CEmitter::emitCall(Expr &e) {
  // Build parameter and argument strings
  std::string params;
  for (auto &p : e.params)
    params += ", " + emitExpr(*p);
  std::string args;
  for (auto &a : e.args)
    args += ", " + emitExpr(*a);

  // Known built-in functions
  if (e.callee == "UInt")
    return "asl_UInt(" + emitExpr(*e.args[0]) + ")";
  if (e.callee == "SInt")
    return "asl_SInt(" + emitExpr(*e.args[0]) + ")";
  if (e.callee == "Zeros")
    return "asl_Zeros(" + emitExpr(*e.params[0]) + ")";
  if (e.callee == "Ones")
    return "asl_Ones(" + emitExpr(*e.params[0]) + ")";
  if (e.callee == "IsZero")
    return "asl_IsZero(" + emitExpr(*e.args[0]) + ")";
  if (e.callee == "ZeroExtend") {
    std::string width =
        e.params.empty() ? "64" : emitExpr(*e.params[0]);
    return "asl_ZeroExtend(" + width + ", " + emitExpr(*e.args[0]) + ")";
  }
  if (e.callee == "SignExtend") {
    std::string width =
        e.params.empty() ? "64" : emitExpr(*e.params[0]);
    return "asl_SignExtend(" + width + ", " + emitExpr(*e.args[0]) + ")";
  }
  if (e.callee == "Extend") {
    std::string width =
        e.params.empty() ? "64" : emitExpr(*e.params[0]);
    return "asl_Extend(" + width + ", " + emitExpr(*e.args[0]) + ", " +
           emitExpr(*e.args[1]) + ")";
  }
  if (e.callee == "AddWithCarry") {
    std::string width = emitExpr(*e.params[0]);
    return "asl_AddWithCarry(" + width + ", " + emitExpr(*e.args[0]) + ", " +
           emitExpr(*e.args[1]) + ", " + emitExpr(*e.args[2]) + ")";
  }
  if (e.callee == "Replicate") {
    std::string n = emitExpr(*e.params[0]);
    return "asl_Replicate(" + n + ", " + emitExpr(*e.args[0]) + ")";
  }
  if (e.callee == "Len")
    return "asl_Len(" + emitExpr(*e.args[0]) + ")";
  if (e.callee == "LSL")
    return "asl_LSL(" + emitExpr(*e.args[0]) + ", " + emitExpr(*e.args[1]) + ")";
  if (e.callee == "LSR")
    return "asl_LSR(" + emitExpr(*e.args[0]) + ", " + emitExpr(*e.args[1]) + ")";
  if (e.callee == "ASR")
    return "asl_ASR(" + emitExpr(*e.args[0]) + ", " + emitExpr(*e.args[1]) + ")";
  if (e.callee == "ROR")
    return "asl_ROR(" + emitExpr(*e.args[0]) + ", " + emitExpr(*e.args[1]) + ")";

  // Known accessors
  if (e.callee == "SP")
    return "aslrt_SP(s, " + (e.params.empty() ? "64" : emitExpr(*e.params[0])) + ")";
  if (e.callee == "X")
    return "aslrt_X(s, " + (e.params.empty() ? "64" : emitExpr(*e.params[0])) +
           ", " + emitExpr(*e.args[0]) + ")";
  if (e.callee == "Mem") {
    std::string size = e.params.empty() ? "0" : emitExpr(*e.params[0]);
    std::string addr = emitExpr(*e.args[0]);
    return "aslrt_Mem(s, " + size + ", bv_to_u64(" + addr + "))";
  }

  // Generic function call: f(s, type_params..., args...)
  return e.callee + "(s" + params + args + ")";
}

std::string CEmitter::emitSlice(Expr &e) {
  std::string base = e.lhs ? emitExpr(*e.lhs) : "0";

  if (e.slices.size() != 1)
    return base + " /* multi-slice */";

  auto &sl = e.slices[0];
  switch (sl.kind) {
  case Slice::Single:
    if (sl.lo)
      return "bv_slice(" + base + ", " + emitExpr(*sl.lo) + ", " +
             emitExpr(*sl.lo) + ")";
    break;
  case Slice::Range:
    if (sl.lo && sl.hi)
      return "bv_slice(" + base + ", " + emitExpr(*sl.lo) + ", " +
             emitExpr(*sl.hi) + ")";
    break;
  case Slice::PlusWidth:
    if (sl.lo && sl.hi)
      return "bv_slice_width(" + base + ", " + emitExpr(*sl.lo) + ", " +
             emitExpr(*sl.hi) + ")";
    break;
  case Slice::StarWidth:
    if (sl.lo && sl.hi) {
      std::string lo = emitExpr(*sl.lo);
      std::string w = emitExpr(*sl.hi);
      return "bv_slice_width(" + base + ", (" + lo + ") * (" + w + "), " + w +
             ")";
    }
    break;
  case Slice::UpTo:
    if (sl.hi)
      return "bv_slice(" + base + ", " + emitExpr(*sl.hi) + " - 1, 0)";
    break;
  }
  return base;
}

std::string CEmitter::emitField(Expr &e) {
  std::string base = e.lhs ? emitExpr(*e.lhs) : "0";
  if (!e.fieldName.empty())
    return base + "." + e.fieldName;
  return base;
}

} // namespace aslkit
