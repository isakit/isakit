//===- TypeAlgebra.h - Type algebra operations ------------------*- C++ -*-===//

#ifndef ASLKIT_SEMA_TYPEALGEBRA_H
#define ASLKIT_SEMA_TYPEALGEBRA_H

#include "aslkit/AST/AST.h"
#include "aslkit/Sema/TypeInfo.h"
#include <optional>
#include <vector>

namespace aslkit {

class Env;

//===----------------------------------------------------------------------===//
// Static expression evaluation
//===----------------------------------------------------------------------===//

/// Evaluate an expression to a concrete integer using the environment.
/// Resolves variable references through let/constant bindings transitively.
std::optional<int64_t> evalInt(const Env &env, const Expr &e);

/// Test if two expressions are equivalent in the environment.
/// Uses concrete evaluation when possible, falls back to structural
/// comparison with commutativity for ADD, MUL, AND, OR, etc.
bool exprEqual(const Env &env, const Expr &e1, const Expr &e2);

//===----------------------------------------------------------------------===//
// Constraint domain operations
//===----------------------------------------------------------------------===//

/// Normalize constraints: remove empty, sort, merge overlapping/adjacent.
std::vector<IntConstraint>
normalizeConstraints(std::vector<IntConstraint> cs);

/// Test if normalized constraint set A is a subset of normalized set B.
bool constraintSubset(const std::vector<IntConstraint> &a,
                      const std::vector<IntConstraint> &b);

/// Union of two constraint sets (result is normalized).
std::vector<IntConstraint>
constraintUnion(const std::vector<IntConstraint> &a,
                const std::vector<IntConstraint> &b);

/// Intersection of two normalized constraint sets (result is normalized).
std::vector<IntConstraint>
constraintIntersect(const std::vector<IntConstraint> &a,
                    const std::vector<IntConstraint> &b);

/// Apply a binary operation to two constraint sets.
/// Supports ADD, SUB, MUL, DIV, DIVRM, MOD, SHL, SHR, EXP.
std::vector<IntConstraint>
constraintBinop(BinaryOp op, const std::vector<IntConstraint> &lhs,
                const std::vector<IntConstraint> &rhs);

/// Filter RHS constraints to remove values that would cause runtime errors.
/// For DIV/DIVRM/MOD: removes zero. For SHL/SHR/EXP: removes negatives.
std::vector<IntConstraint>
filterRhsConstraints(BinaryOp op, const std::vector<IntConstraint> &rhs);

/// Explode small ranges (<=maxSize elements) into individual exact values.
/// Returns the exploded constraints.
std::vector<IntConstraint>
explodeIntervals(const std::vector<IntConstraint> &cs, int64_t maxSize);

/// Full constraint binary operation with filtering, explosion, and reduction.
/// This is the reference's annotate_constraint_binop equivalent.
std::vector<IntConstraint>
constraintBinopFull(BinaryOp op, const std::vector<IntConstraint> &lhs,
                    const std::vector<IntConstraint> &rhs);

//===----------------------------------------------------------------------===//
// Type relation operations
//===----------------------------------------------------------------------===//

/// Structural subtype check: type T structurally conforms to type S.
/// For integers, T's constraint domain must be a subset of S's.
/// For records, S's fields must all appear in T with equal types.
bool subtypeSatisfies(const Env &env, const TyInfo &t, const TyInfo &s);

/// Can a value of type T be used where type S is expected?
/// Includes named subtype relations and anonymous structural checks.
bool typeSatisfies(const Env &env, const TyInfo &t, const TyInfo &s);

/// Structural equality of two types.
bool typeEqual(const Env &env, const TyInfo &a, const TyInfo &b);

/// Find the most specific type that both S and T conform to.
/// Returns nullopt if no common ancestor exists.
std::optional<TyInfo> lowestCommonAncestor(const Env &env, const TyInfo &s,
                                           const TyInfo &t);

} // namespace aslkit

#endif // ASLKIT_SEMA_TYPEALGEBRA_H
