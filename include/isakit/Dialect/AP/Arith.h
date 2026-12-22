//===- Arith.h - Exact arithmetic of the ap dialect -------------*- C++ -*-===//
//
// The semantics of the ap operations on concrete values, shared by the
// folders and the evaluator. Integers are APInts of any width kept in their
// shortest two's complement form, bitvectors are APInts whose bit width is
// the width of the value, and rationals are pairs of integers in lowest terms
// with a positive denominator. A function returns nullopt when the
// precondition of its operation does not hold, or when its result would have
// more bits than the limit it is given.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_DIALECT_AP_ARITH_H
#define ISAKIT_DIALECT_AP_ARITH_H

#include "isakit/Dialect/AP/AP.h"

#include "llvm/ADT/APInt.h"
#include "llvm/ADT/STLFunctionalExtras.h"

#include <optional>

namespace isakit::ap::num {

using llvm::APInt;

/// Returns the value with the fewest bits that represent it in two's
/// complement.
APInt normalize(const APInt &value);

/// Returns the integer with the given value.
APInt integer(int64_t value);

/// The position of the most significant set bit, or -1 for zero.
APInt highestSetBit(const APInt &bits);
/// The position of the least significant set bit, or the width for zero.
APInt lowestSetBit(const APInt &bits);
/// The number of set bits.
APInt countOnes(const APInt &bits);
/// The carry-less product of two bitvectors, whose width is the sum of their
/// widths.
APInt clmul(const APInt &a, const APInt &b);

/// Returns the value as an unsigned 64-bit integer if it is not negative and
/// at most the limit.
std::optional<uint64_t> asSmall(const APInt &value, uint64_t limit);

/// Returns a negative, zero, or positive number as `a` is less than, equal
/// to, or greater than `b`.
int compare(const APInt &a, const APInt &b);

/// Returns whether a predicate holds for the result of a comparison.
bool evaluate(Predicate predicate, int order);

APInt add(const APInt &a, const APInt &b);
APInt sub(const APInt &a, const APInt &b);
APInt mul(const APInt &a, const APInt &b);
APInt neg(const APInt &a);
APInt absolute(const APInt &a);
APInt gcd(const APInt &a, const APInt &b);

std::optional<APInt> div(const APInt &a, const APInt &b);
std::optional<APInt> fdiv(const APInt &a, const APInt &b);
std::optional<APInt> mod(const APInt &a, const APInt &b);
std::optional<APInt> pow(const APInt &a, const APInt &b, unsigned limit);
std::optional<APInt> shl(const APInt &a, const APInt &b, unsigned limit);
std::optional<APInt> shr(const APInt &a, const APInt &b);
std::optional<APInt> floorLog2(const APInt &a);

/// Returns bits `[lo, lo + width)` of the two's complement of an integer.
std::optional<APInt> intExtract(const APInt &a, const APInt &lo,
                                const APInt &width, unsigned limit);

std::optional<APInt> extract(const APInt &bits, const APInt &lo,
                             const APInt &width);
std::optional<APInt> insert(const APInt &bits, const APInt &lo,
                            const APInt &value);
enum class Shift {
  Left,
  LogicalRight,
  ArithmeticRight,
  RotateRight,
  RotateLeft
};

/// Shifts or rotates a bitvector by a non-negative amount.
std::optional<APInt> shift(Shift kind, const APInt &bits, const APInt &amount);
std::optional<APInt> zeroExtend(const APInt &bits, const APInt &width,
                                unsigned limit);
std::optional<APInt> signExtend(const APInt &bits, const APInt &width,
                                unsigned limit);
std::optional<APInt> replicate(const APInt &bits, const APInt &width,
                               unsigned limit);
APInt min(const APInt &a, const APInt &b);
APInt max(const APInt &a, const APInt &b);

APInt toUInt(const APInt &bits);
std::optional<APInt> toSInt(const APInt &bits);

struct Rational {
  APInt numerator;
  APInt denominator;
};

/// Returns the rational in lowest terms. The denominator must not be zero.
Rational rational(const APInt &numerator, const APInt &denominator);

Rational add(const Rational &a, const Rational &b);
Rational sub(const Rational &a, const Rational &b);
Rational mul(const Rational &a, const Rational &b);
Rational neg(const Rational &a);
std::optional<Rational> div(const Rational &a, const Rational &b);
std::optional<Rational> pow(const Rational &a, const APInt &b, unsigned limit);
int compare(const Rational &a, const Rational &b);
APInt round(const Rational &a, APInt::Rounding rounding);
/// The floor of the base-2 logarithm of the absolute value of a nonzero
/// rational.
APInt ilog2(const Rational &a);

/// Returns the number of bits of the larger part of a rational.
unsigned bitWidth(const Rational &a);

/// Returns an integer of a range, drawn with a source of random bits. The
/// bounds of a range too large for one draw are more likely than its other
/// values.
APInt drawBetween(const APInt &lo, const APInt &hi,
                  llvm::function_ref<uint64_t()> random);

} // namespace isakit::ap::num

#endif // ISAKIT_DIALECT_AP_ARITH_H
