//===- Polynomial.cpp - Symbolic polynomial representation ----------------===//

#include "aslkit/Sema/Polynomial.h"
#include "aslkit/AST/AST.h"
#include "aslkit/Sema/Env.h"
#include "aslkit/Sema/TypeInfo.h"
#include <algorithm>
#include <cstdlib>
#include <numeric>

namespace aslkit {

//===----------------------------------------------------------------------===//
// Rational
//===----------------------------------------------------------------------===//

static int64_t gcd(int64_t a, int64_t b) {
  a = std::abs(a);
  b = std::abs(b);
  while (b) {
    a %= b;
    std::swap(a, b);
  }
  return a;
}

Rational::Rational(int64_t n, int64_t d) {
  if (d < 0) {
    n = -n;
    d = -d;
  }
  int64_t g = gcd(std::abs(n), d);
  num = n / g;
  den = d / g;
}

Rational Rational::operator+(const Rational &o) const {
  return {num * o.den + o.num * den, den * o.den};
}

Rational Rational::operator*(const Rational &o) const {
  return {num * o.num, den * o.den};
}

Rational Rational::operator/(const Rational &o) const {
  return {num * o.den, den * o.num};
}

//===----------------------------------------------------------------------===//
// Monomial
//===----------------------------------------------------------------------===//

Monomial Monomial::operator*(const Monomial &o) const {
  Monomial result = *this;
  for (auto &[var, exp] : o.vars) {
    result.vars[var] += exp;
  }
  return result;
}

std::optional<Monomial> Monomial::divide(const Monomial &o) const {
  Monomial result = *this;
  for (auto &[var, exp] : o.vars) {
    auto it = result.vars.find(var);
    if (it == result.vars.end())
      return std::nullopt; // variable not in dividend
    if (it->second < exp)
      return std::nullopt; // exponent too small
    it->second -= exp;
    if (it->second == 0)
      result.vars.erase(it);
  }
  return result;
}

//===----------------------------------------------------------------------===//
// Polynomial
//===----------------------------------------------------------------------===//

Polynomial Polynomial::constant(int64_t v) {
  if (v == 0)
    return {};
  Polynomial p;
  p.terms[Monomial::one()] = Rational(v);
  return p;
}

Polynomial Polynomial::var(const std::string &name) {
  Polynomial p;
  p.terms[Monomial::var(name)] = Rational(1);
  return p;
}

Polynomial Polynomial::operator+(const Polynomial &o) const {
  Polynomial result = *this;
  for (auto &[mono, coeff] : o.terms) {
    auto it = result.terms.find(mono);
    if (it == result.terms.end()) {
      result.terms[mono] = coeff;
    } else {
      Rational sum = it->second + coeff;
      if (sum.isZero())
        result.terms.erase(it);
      else
        it->second = sum;
    }
  }
  return result;
}

Polynomial Polynomial::operator*(const Polynomial &o) const {
  Polynomial result;
  for (auto &[m1, c1] : terms) {
    for (auto &[m2, c2] : o.terms) {
      Monomial mono = m1 * m2;
      Rational coeff = c1 * c2;
      auto it = result.terms.find(mono);
      if (it == result.terms.end()) {
        if (!coeff.isZero())
          result.terms[mono] = coeff;
      } else {
        Rational sum = it->second + coeff;
        if (sum.isZero())
          result.terms.erase(it);
        else
          it->second = sum;
      }
    }
  }
  return result;
}

Polynomial Polynomial::operator-() const {
  Polynomial result;
  for (auto &[mono, coeff] : terms)
    result.terms[mono] = -coeff;
  return result;
}

Polynomial Polynomial::scale(const Rational &factor) const {
  if (factor.isZero())
    return {};
  Polynomial result;
  for (auto &[mono, coeff] : terms)
    result.terms[mono] = coeff * factor;
  return result;
}

std::optional<Polynomial>
Polynomial::divideByTerm(const Rational &factor, const Monomial &mono) const {
  Polynomial result;
  for (auto &[m, c] : terms) {
    auto divided = m.divide(mono);
    if (!divided)
      return std::nullopt;
    result.terms[*divided] = c / factor;
  }
  return result;
}

bool Polynomial::isConstant() const {
  if (terms.empty())
    return true;
  return terms.size() == 1 && terms.begin()->first.isOne();
}

std::optional<int64_t> Polynomial::toInt() const {
  if (terms.empty())
    return 0;
  if (!isConstant())
    return std::nullopt;
  auto &coeff = terms.begin()->second;
  if (!coeff.isInteger())
    return std::nullopt;
  return coeff.toInt();
}

//===----------------------------------------------------------------------===//
// Expression → Polynomial conversion
//===----------------------------------------------------------------------===//

// Thread-local visited set to prevent infinite recursion through
// immutable expression bindings (e.g., let A = B; let B = A;).
static thread_local const Expr *visitedStack[64];
static thread_local int visitedDepth = 0;

static bool isVisited(const Expr *e) {
  for (int i = 0; i < visitedDepth; i++)
    if (visitedStack[i] == e)
      return true;
  return false;
}

struct VisitGuard {
  VisitGuard(const Expr *e) { if (visitedDepth < 64) visitedStack[visitedDepth++] = e; }
  ~VisitGuard() { if (visitedDepth > 0) visitedDepth--; }
};

static std::optional<Polynomial> toIR(const Env &env, const Expr &e) {
  if (visitedDepth >= 64)
    return std::nullopt;

  switch (e.kind) {
  case ExprKind::IntLit: {
    const char *start = e.litValue.c_str();
    char *end = nullptr;
    errno = 0;
    long long val = std::strtoll(start, &end, 0);
    if (end == start || errno == ERANGE)
      return std::nullopt;
    return Polynomial::constant(static_cast<int64_t>(val));
  }

  case ExprKind::Ident: {
    // Try immutable expression binding (with cycle detection).
    if (const Expr *bound = env.lookupImmutableExpr(e.name)) {
      if (!isVisited(bound)) {
        VisitGuard guard(bound);
        auto result = toIR(env, *bound);
        if (result)
          return result;
      }
    }
    // Try variable type — single exact constraint gives a constant.
    if (const TyInfo *ty = env.lookupVar(e.name)) {
      if (ty->constraintKind == ConstraintKind::WellConstrained &&
          ty->constraints.size() == 1 && ty->constraints[0].isExact())
        return Polynomial::constant(ty->constraints[0].lo);
    }
    // Unresolvable variable — represent symbolically.
    return Polynomial::var(e.name);
  }

  case ExprKind::Binary: {
    if (!e.lhs || !e.rhs)
      return std::nullopt;

    switch (e.binaryOp) {
    case BinaryOp::Add: {
      auto l = toIR(env, *e.lhs);
      auto r = toIR(env, *e.rhs);
      if (!l || !r)
        return std::nullopt;
      return *l + *r;
    }
    case BinaryOp::Sub: {
      auto l = toIR(env, *e.lhs);
      auto r = toIR(env, *e.rhs);
      if (!l || !r)
        return std::nullopt;
      return *l + (-*r);
    }
    case BinaryOp::Mul: {
      auto l = toIR(env, *e.lhs);
      auto r = toIR(env, *e.rhs);
      if (!l || !r)
        return std::nullopt;
      return *l * *r;
    }
    case BinaryOp::Div: {
      auto l = toIR(env, *e.lhs);
      auto r = toIR(env, *e.rhs);
      if (!l || !r)
        return std::nullopt;
      // Division by constant: scale by 1/c.
      auto rInt = r->toInt();
      if (rInt && *rInt != 0)
        return l->scale(Rational(1, *rInt));
      // Division by single-term polynomial.
      if (r->terms.size() == 1) {
        auto &[mono, coeff] = *r->terms.begin();
        return l->divideByTerm(coeff, mono);
      }
      return std::nullopt;
    }
    case BinaryOp::Shl: {
      // x << c = x * 2^c (only for constant shift amounts).
      auto l = toIR(env, *e.lhs);
      auto r = toIR(env, *e.rhs);
      if (!l || !r)
        return std::nullopt;
      auto rInt = r->toInt();
      if (rInt && *rInt >= 0 && *rInt < 63)
        return l->scale(Rational(1LL << *rInt));
      return std::nullopt;
    }
    case BinaryOp::Exp: {
      // c1 ^ c2 when both are constants.
      auto l = toIR(env, *e.lhs);
      auto r = toIR(env, *e.rhs);
      if (!l || !r)
        return std::nullopt;
      auto lInt = l->toInt();
      auto rInt = r->toInt();
      if (lInt && rInt && *rInt >= 0 && *rInt < 63) {
        int64_t result = 1;
        for (int64_t i = 0; i < *rInt; i++)
          result *= *lInt;
        return Polynomial::constant(result);
      }
      return std::nullopt;
    }
    case BinaryOp::Mod: {
      // c1 MOD c2 when both are constants.
      auto l = toIR(env, *e.lhs);
      auto r = toIR(env, *e.rhs);
      if (!l || !r)
        return std::nullopt;
      auto lInt = l->toInt();
      auto rInt = r->toInt();
      if (lInt && rInt && *rInt != 0)
        return Polynomial::constant(*lInt % *rInt);
      return std::nullopt;
    }
    case BinaryOp::DivRM: {
      auto l = toIR(env, *e.lhs);
      auto r = toIR(env, *e.rhs);
      if (!l || !r)
        return std::nullopt;
      auto lInt = l->toInt();
      auto rInt = r->toInt();
      if (lInt && rInt && *rInt != 0)
        return Polynomial::constant(*lInt / *rInt);
      return std::nullopt;
    }
    case BinaryOp::Shr: {
      auto l = toIR(env, *e.lhs);
      auto r = toIR(env, *e.rhs);
      if (!l || !r)
        return std::nullopt;
      auto lInt = l->toInt();
      auto rInt = r->toInt();
      if (lInt && rInt && *rInt >= 0 && *rInt < 64)
        return Polynomial::constant(*lInt >> *rInt);
      return std::nullopt;
    }
    // Comparison operators: evaluate to 0/1 when both operands are constant.
    case BinaryOp::Eq:
    case BinaryOp::Ne:
    case BinaryOp::Lt:
    case BinaryOp::Le:
    case BinaryOp::Gt:
    case BinaryOp::Ge: {
      auto l = toIR(env, *e.lhs);
      auto r = toIR(env, *e.rhs);
      if (!l || !r)
        return std::nullopt;
      auto lInt = l->toInt();
      auto rInt = r->toInt();
      if (!lInt || !rInt)
        return std::nullopt;
      bool result = false;
      switch (e.binaryOp) {
      case BinaryOp::Eq: result = *lInt == *rInt; break;
      case BinaryOp::Ne: result = *lInt != *rInt; break;
      case BinaryOp::Lt: result = *lInt < *rInt; break;
      case BinaryOp::Le: result = *lInt <= *rInt; break;
      case BinaryOp::Gt: result = *lInt > *rInt; break;
      case BinaryOp::Ge: result = *lInt >= *rInt; break;
      default: break;
      }
      return Polynomial::constant(result ? 1 : 0);
    }
    default:
      return std::nullopt;
    }
  }

  case ExprKind::Unary:
    if (e.unaryOp == UnaryOp::Neg && e.operand) {
      auto v = toIR(env, *e.operand);
      if (v)
        return -*v;
    }
    return std::nullopt;

  case ExprKind::Paren:
    return e.operand ? toIR(env, *e.operand) : std::nullopt;

  case ExprKind::AsCast:
  case ExprKind::AsConstraint:
    return e.lhs ? toIR(env, *e.lhs) : std::nullopt;

  case ExprKind::Conditional: {
    // if cond then e1 else e2 — evaluate if condition is constant.
    if (!e.cond || !e.thenExpr || !e.elseExpr)
      return std::nullopt;
    auto cond = toIR(env, *e.cond);
    if (!cond)
      return std::nullopt;
    auto condVal = cond->toInt();
    if (!condVal)
      return std::nullopt;
    // ASL booleans: TRUE != 0, FALSE == 0.
    return *condVal ? toIR(env, *e.thenExpr) : toIR(env, *e.elseExpr);
  }

  case ExprKind::BoolLit:
    return Polynomial::constant(e.boolValue ? 1 : 0);

  default:
    return std::nullopt;
  }
}

std::optional<Polynomial> exprToPolynomial(const Env &env, const Expr &e) {
  return toIR(env, e);
}

} // namespace aslkit
