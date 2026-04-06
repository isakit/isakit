//===- Polynomial.h - Symbolic polynomial representation --------*- C++ -*-===//
//
// Implements a symbolic polynomial algebra for expression normalization and
// equality checking. Mirrors the reference implementation's StaticModel.ml.
//
// A Polynomial represents an integer expression as a sum of terms, where each
// term is a product of variables raised to positive integer exponents
// (a Monomial) multiplied by a rational coefficient. This representation
// canonicalizes expressions so that e.g. (A+B) and (B+A) produce identical
// polynomials, enabling efficient equality checking.
//
//===----------------------------------------------------------------------===//

#ifndef ASLKIT_SEMA_POLYNOMIAL_H
#define ASLKIT_SEMA_POLYNOMIAL_H

#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace aslkit {

struct Expr;
class Env;

//===----------------------------------------------------------------------===//
// Rational number (num/den, den > 0, simplified)
//===----------------------------------------------------------------------===//

struct Rational {
  int64_t num;
  int64_t den; // always > 0

  Rational() : num(0), den(1) {}
  explicit Rational(int64_t n) : num(n), den(1) {}
  Rational(int64_t n, int64_t d);

  bool isZero() const { return num == 0; }
  bool isInteger() const { return den == 1; }
  int64_t toInt() const { return num / den; }

  bool operator==(const Rational &o) const {
    return num == o.num && den == o.den;
  }
  Rational operator+(const Rational &o) const;
  Rational operator*(const Rational &o) const;
  Rational operator/(const Rational &o) const;
  Rational operator-() const { return {-num, den}; }
};

//===----------------------------------------------------------------------===//
// Monomial: product of variables with positive integer exponents.
// X^2 * Y is {{"X",2}, {"Y",1}}. The constant 1 is {}.
//===----------------------------------------------------------------------===//

struct Monomial {
  std::map<std::string, int> vars;

  bool operator<(const Monomial &o) const { return vars < o.vars; }
  bool operator==(const Monomial &o) const { return vars == o.vars; }

  bool isOne() const { return vars.empty(); }

  static Monomial one() { return {}; }
  static Monomial var(const std::string &name) { return {{{name, 1}}}; }

  Monomial operator*(const Monomial &o) const;
  std::optional<Monomial> divide(const Monomial &o) const;
};

//===----------------------------------------------------------------------===//
// Polynomial: sum of monomial*coefficient terms.
// 2*X^2 - 3*X + 5 is {{X^2 -> 2, X -> -3, {} -> 5}}.
//===----------------------------------------------------------------------===//

struct Polynomial {
  std::map<Monomial, Rational> terms;

  bool isZero() const { return terms.empty(); }

  static Polynomial zero() { return {}; }
  static Polynomial constant(int64_t v);
  static Polynomial var(const std::string &name);

  Polynomial operator+(const Polynomial &o) const;
  Polynomial operator*(const Polynomial &o) const;
  Polynomial operator-() const;
  Polynomial scale(const Rational &factor) const;
  std::optional<Polynomial> divideByTerm(const Rational &factor,
                                         const Monomial &mono) const;

  /// True if the polynomial is a single constant (no variables).
  bool isConstant() const;
  /// Extract concrete integer value if constant with denominator 1.
  std::optional<int64_t> toInt() const;
  bool operator==(const Polynomial &o) const { return terms == o.terms; }
};

//===----------------------------------------------------------------------===//
// Expression ↔ Polynomial conversion
//===----------------------------------------------------------------------===//

/// Convert an AST expression to polynomial form.
/// Returns nullopt if the expression can't be represented (non-arithmetic).
std::optional<Polynomial> exprToPolynomial(const Env &env, const Expr &e);

} // namespace aslkit

#endif // ASLKIT_SEMA_POLYNOMIAL_H
