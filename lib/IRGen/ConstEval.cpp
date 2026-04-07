//===- ConstEval.cpp - ASL constant expression evaluator ---------*- C++ -*-===//
//
// A mini interpreter that evaluates ASL AST expressions to compile-time
// constants.  Used during IRGen to resolve type parameters, bitvector widths,
// slice bounds, and other expressions that must be statically known.
//
//===----------------------------------------------------------------------===//

#include "IRGenInternals.h"

using namespace aslkit;
using namespace aslkit::ast;

/// Evaluate an ASL expression as a signed 64-bit integer constant.
/// Returns std::nullopt when the expression is not statically evaluable.
static std::optional<int64_t>
evalInt(const Expr &expr, const Context::ParamBindings &params) {
  // Integer literals.
  if (const auto *lit = std::get_if<ELiteral>(&expr.desc)) {
    if (const auto *i = std::get_if<LitInt>(&lit->value)) {
      int64_t val;
      if (!llvm::StringRef(i->value).getAsInteger(10, val))
        return val;
    }
    if (const auto *b = std::get_if<LitBool>(&lit->value))
      return b->value ? 1 : 0;
    return std::nullopt;
  }

  // Parameter / variable lookup.
  if (const auto *var = std::get_if<EVar>(&expr.desc)) {
    auto it = params.find(var->name);
    if (it != params.end())
      return it->second.getSExtValue();
    return std::nullopt;
  }

  // Binary operators.
  if (const auto *binop = std::get_if<EBinop>(&expr.desc)) {
    auto lhs = evalInt(*binop->lhs, params);
    auto rhs = evalInt(*binop->rhs, params);
    if (!lhs || !rhs)
      return std::nullopt;
    switch (binop->op) {
    case BinOp::ADD:
      return *lhs + *rhs;
    case BinOp::SUB:
      return *lhs - *rhs;
    case BinOp::MUL:
      return *lhs * *rhs;
    case BinOp::DIV:
    case BinOp::DIVRM:
      if (*rhs == 0)
        return std::nullopt;
      return *lhs / *rhs;
    case BinOp::MOD:
      if (*rhs == 0)
        return std::nullopt;
      return *lhs % *rhs;
    case BinOp::POW: {
      int64_t base = *lhs, exp = *rhs, result = 1;
      if (exp < 0)
        return std::nullopt;
      for (int64_t i = 0; i < exp; i++)
        result *= base;
      return result;
    }
    case BinOp::SHL:
      return *lhs << *rhs;
    case BinOp::SHR:
      return *lhs >> *rhs;
    case BinOp::EQ:
      return (*lhs == *rhs) ? 1 : 0;
    case BinOp::NE:
      return (*lhs != *rhs) ? 1 : 0;
    case BinOp::LT:
      return (*lhs < *rhs) ? 1 : 0;
    case BinOp::LE:
      return (*lhs <= *rhs) ? 1 : 0;
    case BinOp::GT:
      return (*lhs > *rhs) ? 1 : 0;
    case BinOp::GE:
      return (*lhs >= *rhs) ? 1 : 0;
    default:
      return std::nullopt;
    }
  }

  // Unary operators.
  if (const auto *unop = std::get_if<EUnop>(&expr.desc)) {
    auto val = evalInt(*unop->expr, params);
    if (!val)
      return std::nullopt;
    switch (unop->op) {
    case UnOp::NEG:
      return -*val;
    case UnOp::BNOT:
      return *val ? 0 : 1;
    default:
      return std::nullopt;
    }
  }

  // Conditional expressions: if cond then a else b.
  if (const auto *cond = std::get_if<ECond>(&expr.desc)) {
    auto cv = evalInt(*cond->cond, params);
    if (!cv)
      return std::nullopt;
    return *cv ? evalInt(*cond->thenE, params) : evalInt(*cond->elseE, params);
  }

  return std::nullopt;
}

std::optional<unsigned> Context::evalConstUInt(const Expr &expr,
                                               const ParamBindings &params) {
  auto val = evalInt(expr, params);
  if (!val || *val < 0)
    return std::nullopt;
  return static_cast<unsigned>(*val);
}
