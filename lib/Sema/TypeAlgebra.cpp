//===- TypeAlgebra.cpp - Type algebra operations --------------------------===//
//
// Implements constraint domain operations and type relation checks for ASL1.
// The constraint arithmetic follows the extremities approach from the
// reference implementation (StaticOperations.ml): for each binary operation,
// we determine which operand extremities (lo/hi endpoints) to combine, then
// take the union of all resulting ranges.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Sema/TypeAlgebra.h"
#include "aslkit/Sema/Env.h"
#include "aslkit/Sema/Polynomial.h"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>

namespace aslkit {

//===----------------------------------------------------------------------===//
// Static expression evaluation
//===----------------------------------------------------------------------===//

std::optional<int64_t> evalInt(const Env &env, const Expr &e) {
  auto poly = exprToPolynomial(env, e);
  if (!poly)
    return std::nullopt;
  return poly->toInt();
}

bool exprEqual(const Env &env, const Expr &e1, const Expr &e2) {
  auto p1 = exprToPolynomial(env, e1);
  auto p2 = exprToPolynomial(env, e2);
  if (p1 && p2)
    return *p1 == *p2;
  return false;
}

//===----------------------------------------------------------------------===//
// Constraint normalization
//===----------------------------------------------------------------------===//

std::vector<IntConstraint>
normalizeConstraints(std::vector<IntConstraint> cs) {
  // Remove empty constraints (lo > hi).
  cs.erase(
      std::remove_if(cs.begin(), cs.end(),
                     [](const IntConstraint &c) { return c.lo > c.hi; }),
      cs.end());

  if (cs.empty())
    return cs;

  // Sort by lo, breaking ties by wider range first.
  std::sort(cs.begin(), cs.end(),
            [](const IntConstraint &a, const IntConstraint &b) {
              return a.lo < b.lo || (a.lo == b.lo && a.hi > b.hi);
            });

  // Merge overlapping and adjacent intervals.
  std::vector<IntConstraint> result;
  result.push_back(cs[0]);
  for (size_t i = 1; i < cs.size(); i++) {
    auto &last = result.back();
    // Adjacent: cs[i].lo == last.hi + 1 (guard against overflow).
    if (cs[i].lo <= last.hi ||
        (last.hi < INT64_MAX && cs[i].lo <= last.hi + 1)) {
      last.hi = std::max(last.hi, cs[i].hi);
    } else {
      result.push_back(cs[i]);
    }
  }
  return result;
}

//===----------------------------------------------------------------------===//
// Constraint subset
//===----------------------------------------------------------------------===//

bool constraintSubset(const std::vector<IntConstraint> &a,
                      const std::vector<IntConstraint> &b) {
  if (a.empty())
    return true;
  if (b.empty())
    return false;

  // Both inputs are normalized (sorted, non-overlapping).
  // For each interval in A, find a containing interval in B.
  size_t j = 0;
  for (const auto &ca : a) {
    while (j < b.size() && b[j].hi < ca.lo)
      j++;
    if (j >= b.size() || b[j].lo > ca.lo || b[j].hi < ca.hi)
      return false;
  }
  return true;
}

//===----------------------------------------------------------------------===//
// Constraint union and intersection
//===----------------------------------------------------------------------===//

std::vector<IntConstraint>
constraintUnion(const std::vector<IntConstraint> &a,
                const std::vector<IntConstraint> &b) {
  std::vector<IntConstraint> result;
  result.reserve(a.size() + b.size());
  result.insert(result.end(), a.begin(), a.end());
  result.insert(result.end(), b.begin(), b.end());
  return normalizeConstraints(std::move(result));
}

std::vector<IntConstraint>
constraintIntersect(const std::vector<IntConstraint> &a,
                    const std::vector<IntConstraint> &b) {
  std::vector<IntConstraint> result;
  size_t i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    int64_t lo = std::max(a[i].lo, b[j].lo);
    int64_t hi = std::min(a[i].hi, b[j].hi);
    if (lo <= hi)
      result.push_back({lo, hi});
    if (a[i].hi < b[j].hi)
      i++;
    else
      j++;
  }
  return result;
}

//===----------------------------------------------------------------------===//
// Saturating arithmetic helpers
//===----------------------------------------------------------------------===//

static int64_t saturatingAdd(int64_t a, int64_t b) {
  if (b > 0 && a > INT64_MAX - b)
    return INT64_MAX;
  if (b < 0 && a < INT64_MIN - b)
    return INT64_MIN;
  return a + b;
}

static int64_t saturatingSub(int64_t a, int64_t b) {
  if (b < 0 && a > INT64_MAX + b)
    return INT64_MAX;
  if (b > 0 && a < INT64_MIN + b)
    return INT64_MIN;
  return a - b;
}

static int64_t saturatingMul(int64_t a, int64_t b) {
  if (a == 0 || b == 0)
    return 0;
  if ((a > 0) == (b > 0)) {
    // Same sign -> positive result.
    if (a > 0 ? a > INT64_MAX / b : a < INT64_MAX / b)
      return INT64_MAX;
  } else {
    // Different sign -> negative result.
    if (a > 0 ? b < INT64_MIN / a : a < INT64_MIN / b)
      return INT64_MIN;
  }
  return a * b;
}

static int64_t intPow(int64_t base, int64_t exp) {
  if (exp < 0)
    return 0;
  if (exp == 0)
    return 1;
  int64_t result = 1;
  for (int64_t i = 0; i < exp && i < 63; i++) {
    int64_t prev = result;
    result = saturatingMul(result, base);
    if (result == INT64_MAX || result == INT64_MIN)
      return result;
    (void)prev;
  }
  return result;
}

/// Apply a binary operation to two concrete values.
static int64_t applyOp(BinaryOp op, int64_t a, int64_t b) {
  switch (op) {
  case BinaryOp::Add:
    return saturatingAdd(a, b);
  case BinaryOp::Sub:
    return saturatingSub(a, b);
  case BinaryOp::Mul:
    return saturatingMul(a, b);
  case BinaryOp::Div:
  case BinaryOp::DivRM:
    if (b == 0)
      return 0;
    return a / b;
  case BinaryOp::Mod:
    if (b == 0)
      return 0;
    {
      int64_t r = a % b;
      // ASL MOD is always non-negative.
      return r < 0 ? r + std::abs(b) : r;
    }
  case BinaryOp::Shl:
    if (b < 0 || b >= 64)
      return 0;
    return a << b;
  case BinaryOp::Shr:
    if (b < 0 || b >= 64)
      return 0;
    return a >> b;
  case BinaryOp::Exp:
    return intPow(a, b);
  default:
    return 0;
  }
}

//===----------------------------------------------------------------------===//
// Constraint arithmetic via extremities
//===----------------------------------------------------------------------===//
//
// For each binary operation we determine which endpoint combinations of the
// two input intervals can produce the minimum and maximum of the result
// interval.  Operations that are monotonically increasing in both operands
// (ADD) need only one pair; non-monotonic operations (MUL) need all four
// corner combinations.
//
// Reference: StaticOperations.ml possible_extremities_{left,right}.

using ExtPairs = std::vector<std::pair<int64_t, int64_t>>;

/// Which (lo, hi) pairs to try for the left operand.
static ExtPairs leftExtremities(BinaryOp op, int64_t a, int64_t b) {
  if (op == BinaryOp::Mul)
    return {{a, a}, {a, b}, {b, a}, {b, b}};
  // ADD, SUB, DIV, DIVRM, SHL, SHR are left-increasing.
  return {{a, b}};
}

/// Which (lo, hi) pairs to try for the right operand.
static ExtPairs rightExtremities(BinaryOp op, int64_t c, int64_t d) {
  switch (op) {
  case BinaryOp::Add:
    return {{c, d}};
  case BinaryOp::Sub:
    // Right-decreasing: swap endpoints.
    return {{d, c}};
  case BinaryOp::Mul:
    return {{c, c}, {c, d}, {d, c}, {d, d}};
  case BinaryOp::Shl:
  case BinaryOp::Shr:
    // Shift amount may cross zero.
    if (c <= 0 && d >= 0)
      return {{d, 0}, {0, d}};
    return {{c, d}};
  case BinaryOp::Div:
  case BinaryOp::DivRM:
    // Divisor sign changes monotonicity; avoid zero.
    if (c <= 1 && d >= 1)
      return {{1, d}, {d, 1}};
    return {{c, d}};
  default:
    return {{c, d}};
  }
}

/// Compute result constraints for one pair of input constraints using the
/// extremities approach.
static std::vector<IntConstraint>
applyBinopExtremities(BinaryOp op, const IntConstraint &c1,
                      const IntConstraint &c2) {
  if (c1.isExact() && c2.isExact())
    return {IntConstraint::exact(applyOp(op, c1.lo, c2.lo))};

  std::vector<IntConstraint> result;

  if (c2.isExact()) {
    for (auto [a, b] : leftExtremities(op, c1.lo, c1.hi))
      result.push_back({applyOp(op, a, c2.lo), applyOp(op, b, c2.lo)});
  } else if (c1.isExact()) {
    for (auto [c, d] : rightExtremities(op, c2.lo, c2.hi))
      result.push_back({applyOp(op, c1.lo, c), applyOp(op, c1.lo, d)});
  } else {
    for (auto [a, b] : leftExtremities(op, c1.lo, c1.hi))
      for (auto [c, d] : rightExtremities(op, c2.lo, c2.hi))
        result.push_back({applyOp(op, a, c), applyOp(op, b, d)});
  }

  return result;
}

/// MOD constraint: result is in [0, |modulus|-1].
static std::vector<IntConstraint> constraintMod(const IntConstraint &c2) {
  int64_t bound = std::max(std::abs(c2.lo), std::abs(c2.hi));
  if (bound == 0)
    return {};
  return {IntConstraint::range(0, bound - 1)};
}

/// POW constraint: compute all corner values and form a bounding range.
static std::vector<IntConstraint>
constraintPow(const IntConstraint &c1, const IntConstraint &c2) {
  std::vector<int64_t> values;

  auto tryAdd = [&](int64_t base, int64_t exp) {
    if (exp >= 0)
      values.push_back(intPow(base, exp));
  };

  // All four corners.
  tryAdd(c1.lo, c2.lo);
  tryAdd(c1.lo, c2.hi);
  tryAdd(c1.hi, c2.lo);
  tryAdd(c1.hi, c2.hi);

  // Negative base with even/odd exponents can produce both signs.
  if (c1.lo < 0) {
    int64_t absMax = std::max(std::abs(c1.lo),
                              c1.hi < 0 ? std::abs(c1.hi) : std::abs(c1.lo));
    for (int64_t exp : {c2.lo, c2.hi}) {
      if (exp >= 0) {
        int64_t v = intPow(absMax, exp);
        values.push_back(v);
        values.push_back(-v);
      }
    }
  }

  // 0^0 = 1.
  if (c1.lo <= 0 && c1.hi >= 0 && c2.lo <= 0 && c2.hi >= 0)
    values.push_back(1);

  if (values.empty())
    return {};

  auto [minIt, maxIt] = std::minmax_element(values.begin(), values.end());
  return {IntConstraint::range(*minIt, *maxIt)};
}

std::vector<IntConstraint>
constraintBinop(BinaryOp op, const std::vector<IntConstraint> &lhs,
                const std::vector<IntConstraint> &rhs) {
  if (lhs.empty() || rhs.empty())
    return {};

  std::vector<IntConstraint> result;

  switch (op) {
  case BinaryOp::Mod:
    for (const auto &c2 : rhs) {
      auto r = constraintMod(c2);
      result.insert(result.end(), r.begin(), r.end());
    }
    break;

  case BinaryOp::Exp:
    for (const auto &c1 : lhs)
      for (const auto &c2 : rhs) {
        auto r = constraintPow(c1, c2);
        result.insert(result.end(), r.begin(), r.end());
      }
    break;

  default:
    // ADD, SUB, MUL, DIV, DIVRM, SHL, SHR use extremities.
    for (const auto &c1 : lhs)
      for (const auto &c2 : rhs) {
        auto r = applyBinopExtremities(op, c1, c2);
        result.insert(result.end(), r.begin(), r.end());
      }
    break;
  }

  return normalizeConstraints(std::move(result));
}

//===----------------------------------------------------------------------===//
// Constraint refinement and filtering (Phase 5.5)
//===----------------------------------------------------------------------===//

std::vector<IntConstraint>
filterRhsConstraints(BinaryOp op, const std::vector<IntConstraint> &rhs) {
  std::vector<IntConstraint> result;
  for (const auto &c : rhs) {
    switch (op) {
    // Shift/power: require non-negative.
    case BinaryOp::Shl:
    case BinaryOp::Shr:
    case BinaryOp::Exp:
      if (c.hi < 0)
        continue; // entirely negative, skip
      result.push_back({std::max(c.lo, (int64_t)0), c.hi});
      break;
    // Division/modulo: require strictly positive.
    case BinaryOp::Div:
    case BinaryOp::DivRM:
    case BinaryOp::Mod:
      if (c.hi <= 0)
        continue; // entirely non-positive, skip
      result.push_back({std::max(c.lo, (int64_t)1), c.hi});
      break;
    default:
      result.push_back(c);
      break;
    }
  }
  return normalizeConstraints(std::move(result));
}

std::vector<IntConstraint>
explodeIntervals(const std::vector<IntConstraint> &cs, int64_t maxSize) {
  std::vector<IntConstraint> result;
  for (const auto &c : cs) {
    if (c.isExact()) {
      result.push_back(c);
    } else {
      int64_t size = c.hi - c.lo + 1;
      if (size <= maxSize && size > 0) {
        // Explode to individual values.
        for (int64_t v = c.lo; v <= c.hi; v++)
          result.push_back(IntConstraint::exact(v));
      } else {
        // Too large to explode, keep as range.
        result.push_back(c);
      }
    }
  }
  return result;
}

/// Whether a binary operation can cause constraint explosion (result set
/// much larger than input sets).
static bool binopIsExploding(BinaryOp op) {
  switch (op) {
  case BinaryOp::Add:
  case BinaryOp::Sub:
    return false;
  default:
    return true;
  }
}

std::vector<IntConstraint>
constraintBinopFull(BinaryOp op, const std::vector<IntConstraint> &lhs,
                    const std::vector<IntConstraint> &rhs) {
  // 1. Filter RHS to remove invalid values.
  auto filteredRhs = filterRhsConstraints(op, rhs);
  if (filteredRhs.empty() && !rhs.empty())
    return {}; // all RHS values were invalid

  // 2. For exploding operations, explode small intervals.
  static constexpr int64_t kMaxExplodedInterval = 1 << 14; // 2^14
  static constexpr int64_t kMaxConstraintSize = 1 << 17;   // 2^17

  std::vector<IntConstraint> lhsArg = lhs;
  std::vector<IntConstraint> rhsArg = filteredRhs;

  if (binopIsExploding(op)) {
    lhsArg = explodeIntervals(lhs, kMaxExplodedInterval);
    rhsArg = explodeIntervals(filteredRhs, kMaxExplodedInterval);

    // Check if the result set would be too large.
    int64_t lSize = static_cast<int64_t>(lhsArg.size());
    int64_t rSize = static_cast<int64_t>(rhsArg.size());
    int64_t expectedSize = (op == BinaryOp::Mod) ? rSize : lSize * rSize;
    if (expectedSize > kMaxConstraintSize) {
      // Too large — fall back to unexploded constraints (precision loss).
      lhsArg = lhs;
      rhsArg = filteredRhs;
    }
  }

  // 3. Apply the operation.
  return constraintBinop(op, lhsArg, rhsArg);
}

//===----------------------------------------------------------------------===//
// Type equality
//===----------------------------------------------------------------------===//

/// Compare bitvector widths using concrete values when available,
/// falling back to symbolic expression equality.
static bool widthEqual(const Env &env, const TyInfo &a, const TyInfo &b) {
  int64_t aw = a.effectiveWidth();
  int64_t bw = b.effectiveWidth();
  // Both concrete and equal.
  if (aw >= 0 && bw >= 0)
    return aw == bw;
  // At least one is dynamic — try expression comparison.
  if (a.widthExpr && b.widthExpr)
    return exprEqual(env, *a.widthExpr, *b.widthExpr);
  // One concrete, one dynamic — try evaluating the dynamic one.
  if (a.widthExpr && bw >= 0) {
    auto av = evalInt(env, *a.widthExpr);
    return av && *av == bw;
  }
  if (b.widthExpr && aw >= 0) {
    auto bv = evalInt(env, *b.widthExpr);
    return bv && *bv == aw;
  }
  return false;
}

bool typeEqual(const Env &env, const TyInfo &a, const TyInfo &b) {
  // Bit and Bits(1) are equal for type algebra purposes.
  if (a.isBitvector() && b.isBitvector())
    return widthEqual(env, a, b);

  if (a.kind != b.kind)
    return false;

  switch (a.kind) {
  case TyKind::Integer:
    if (a.constraintKind != b.constraintKind)
      return false;
    if (a.constraintKind == ConstraintKind::WellConstrained) {
      if (a.constraints.size() != b.constraints.size())
        return false;
      for (size_t i = 0; i < a.constraints.size(); i++)
        if (a.constraints[i].lo != b.constraints[i].lo ||
            a.constraints[i].hi != b.constraints[i].hi)
          return false;
    }
    if (a.constraintKind == ConstraintKind::Parameterized)
      return a.paramName == b.paramName;
    return true;

  case TyKind::Boolean:
  case TyKind::Real:
  case TyKind::String:
    return true;

  case TyKind::Named:
    return a.name == b.name;

  case TyKind::Enum:
    return a.fieldNames == b.fieldNames;

  case TyKind::Tuple:
    if (a.elements.size() != b.elements.size())
      return false;
    for (size_t i = 0; i < a.elements.size(); i++)
      if (!typeEqual(env, a.elements[i], b.elements[i]))
        return false;
    return true;

  case TyKind::Record:
  case TyKind::Exception:
    if (a.fieldNames.size() != b.fieldNames.size())
      return false;
    for (size_t i = 0; i < a.fieldNames.size(); i++) {
      if (a.fieldNames[i] != b.fieldNames[i])
        return false;
      if (!typeEqual(env, a.elements[i], b.elements[i]))
        return false;
    }
    return true;

  case TyKind::Array:
    return a.name == b.name;

  // Bits/Bit handled above.
  case TyKind::Bits:
  case TyKind::Bit:
    return false;
  }

  return false;
}

//===----------------------------------------------------------------------===//
// Subtype satisfaction
//===----------------------------------------------------------------------===//

/// Resolve a named type to its underlying structure via the environment.
static const TyInfo &getStructure(const Env &env, const TyInfo &ty) {
  if (ty.kind == TyKind::Named) {
    if (const TyInfo *resolved = env.lookupType(ty.name))
      return *resolved;
  }
  return ty;
}

bool subtypeSatisfies(const Env &env, const TyInfo &t, const TyInfo &s) {
  const TyInfo &st = getStructure(env, t);
  const TyInfo &ss = getStructure(env, s);

  // Handle Bit/Bits unification: both are bitvector-like.
  if (st.isBitvector() && ss.isBitvector()) {
    if (widthEqual(env, st, ss))
      return true;
    // If either width is dynamic (unresolvable parameter), accept.
    // The reference handles this via symbolic domain comparison which can
    // prove subset for symbolic expressions. Our concrete evaluator can't
    // resolve parameterized widths, so we accept conservatively.
    int64_t tw = st.effectiveWidth();
    int64_t sw = ss.effectiveWidth();
    if (tw < 0 || sw < 0)
      return true;
    // Both concrete and different.
    return false;
  }

  if (st.kind != ss.kind)
    return false;

  switch (ss.kind) {
  case TyKind::Integer:
    // Everything satisfies unconstrained integer.
    if (ss.constraintKind == ConstraintKind::Unconstrained)
      return true;
    // Unconstrained does not satisfy constrained.
    if (st.constraintKind == ConstraintKind::Unconstrained)
      return false;
    // Pending-constrained: can't check statically, accept conservatively.
    if (st.constraintKind == ConstraintKind::PendingConstrained ||
        ss.constraintKind == ConstraintKind::PendingConstrained)
      return true;
    // Both well-constrained: subset check.
    if (st.constraintKind == ConstraintKind::WellConstrained &&
        ss.constraintKind == ConstraintKind::WellConstrained)
      return constraintSubset(st.constraints, ss.constraints);
    // Both parameterized: same parameter name.
    if (st.constraintKind == ConstraintKind::Parameterized &&
        ss.constraintKind == ConstraintKind::Parameterized)
      return st.paramName == ss.paramName;
    return false;

  case TyKind::Boolean:
  case TyKind::Real:
  case TyKind::String:
    return true;

  case TyKind::Enum:
    return st.fieldNames == ss.fieldNames;

  case TyKind::Tuple:
    if (st.elements.size() != ss.elements.size())
      return false;
    for (size_t i = 0; i < ss.elements.size(); i++)
      if (!typeSatisfies(env, st.elements[i], ss.elements[i]))
        return false;
    return true;

  case TyKind::Record:
  case TyKind::Exception:
    // S's fields must all appear in T with equal types (structural subtyping).
    for (size_t i = 0; i < ss.fieldNames.size(); i++) {
      bool found = false;
      for (size_t j = 0; j < st.fieldNames.size(); j++) {
        if (ss.fieldNames[i] == st.fieldNames[j]) {
          if (!typeEqual(env, st.elements[j], ss.elements[i]))
            return false;
          found = true;
          break;
        }
      }
      if (!found)
        return false;
    }
    return true;

  case TyKind::Array:
  case TyKind::Named:
    return st.name == ss.name;

  // Bits/Bit handled above.
  case TyKind::Bits:
  case TyKind::Bit:
    return false;
  }

  return false;
}

//===----------------------------------------------------------------------===//
// Type satisfaction
//===----------------------------------------------------------------------===//

bool typeSatisfies(const Env &env, const TyInfo &t, const TyInfo &s) {
  // Named subtype hierarchy.
  if (t.kind == TyKind::Named && s.kind == TyKind::Named) {
    if (t.name == s.name)
      return true;
    if (env.isSubtypeOf(t.name, s.name))
      return true;
  }

  // If either type is anonymous (not named), use structural check.
  if (t.kind != TyKind::Named || s.kind != TyKind::Named) {
    if (subtypeSatisfies(env, t, s))
      return true;
  }

  // Anonymous bitvector matches a named bitvector type of the same width.
  if (t.isBitvector() && s.kind == TyKind::Named) {
    const TyInfo &ss = getStructure(env, s);
    if (ss.isBitvector())
      return widthEqual(env, t, ss);
  }

  return false;
}

//===----------------------------------------------------------------------===//
// Lowest common ancestor
//===----------------------------------------------------------------------===//

std::optional<TyInfo> lowestCommonAncestor(const Env &env, const TyInfo &s,
                                           const TyInfo &t) {
  // Equal types.
  if (typeEqual(env, s, t))
    return s;

  // Both named: try the named hierarchy, then fall back to structure.
  if (s.kind == TyKind::Named && t.kind == TyKind::Named) {
    auto ancestor = env.commonSupertype(s.name, t.name);
    if (ancestor)
      return TyInfo::makeNamed(*ancestor);
    // Fall back to structural comparison of underlying types.
    return lowestCommonAncestor(env, getStructure(env, s),
                                getStructure(env, t));
  }

  // One named, one not: resolve and retry.
  if (s.kind == TyKind::Named)
    return lowestCommonAncestor(env, getStructure(env, s), t);
  if (t.kind == TyKind::Named)
    return lowestCommonAncestor(env, s, getStructure(env, t));

  // Both bitvector-like: widths must match.
  if (s.isBitvector() && t.isBitvector()) {
    if (widthEqual(env, s, t)) {
      TyInfo result = TyInfo::makeBits(s.effectiveWidth());
      result.widthExpr = s.widthExpr;
      return result;
    }
    return std::nullopt;
  }

  // Different kinds: no common ancestor.
  if (s.kind != t.kind)
    return std::nullopt;

  switch (s.kind) {
  case TyKind::Integer: {
    // Unconstrained is the top of the integer lattice.
    if (s.constraintKind == ConstraintKind::Unconstrained ||
        t.constraintKind == ConstraintKind::Unconstrained)
      return TyInfo::makeInteger();
    // Both well-constrained: union of constraint domains.
    if (s.constraintKind == ConstraintKind::WellConstrained &&
        t.constraintKind == ConstraintKind::WellConstrained) {
      auto cs = constraintUnion(s.constraints, t.constraints);
      return TyInfo::makeConstrainedInteger(std::move(cs));
    }
    // Parameterized or mixed: fall back to unconstrained.
    return TyInfo::makeInteger();
  }

  case TyKind::Tuple: {
    if (s.elements.size() != t.elements.size())
      return std::nullopt;
    std::vector<TyInfo> elems;
    for (size_t i = 0; i < s.elements.size(); i++) {
      auto e = lowestCommonAncestor(env, s.elements[i], t.elements[i]);
      if (!e)
        return std::nullopt;
      elems.push_back(std::move(*e));
    }
    return TyInfo::makeTuple(std::move(elems));
  }

  case TyKind::Array:
    if (s.name == t.name)
      return s;
    return std::nullopt;

  case TyKind::Enum:
    if (s.fieldNames == t.fieldNames)
      return s;
    return std::nullopt;

  case TyKind::Boolean:
  case TyKind::Real:
  case TyKind::String:
    return s;

  case TyKind::Record:
  case TyKind::Exception: {
    // Records/exceptions: LCA is the intersection of fields with equal types.
    // Both types must contribute every field of the result (structural LCA).
    std::vector<std::string> commonNames;
    std::vector<TyInfo> commonTypes;
    for (size_t i = 0; i < s.fieldNames.size(); i++) {
      for (size_t j = 0; j < t.fieldNames.size(); j++) {
        if (s.fieldNames[i] == t.fieldNames[j] &&
            typeEqual(env, s.elements[i], t.elements[j])) {
          commonNames.push_back(s.fieldNames[i]);
          commonTypes.push_back(s.elements[i]);
          break;
        }
      }
    }
    if (commonNames.empty())
      return std::nullopt;
    return TyInfo::makeRecord("", std::move(commonNames),
                              std::move(commonTypes));
  }

  default:
    return std::nullopt;
  }
}

} // namespace aslkit
