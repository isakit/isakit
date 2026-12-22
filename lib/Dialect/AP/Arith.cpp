//===- Arith.cpp - Exact arithmetic of the ap dialect ---------------------===//
//
// Arithmetic widens its operands enough that the exact result fits, then
// normalizes the result.
//
//===----------------------------------------------------------------------===//

#include "isakit/Dialect/AP/Arith.h"

using namespace isakit::ap;
using namespace isakit::ap::num;

APInt num::normalize(const APInt &value) {
  return value.sextOrTrunc(std::max(1u, value.getSignificantBits()));
}

APInt num::integer(int64_t value) { return normalize(APInt(64, value, true)); }

APInt num::highestSetBit(const APInt &bits) {
  return integer(static_cast<int64_t>(bits.getActiveBits()) - 1);
}

APInt num::lowestSetBit(const APInt &bits) {
  return integer(bits.isZero() ? bits.getBitWidth() : bits.countr_zero());
}

APInt num::countOnes(const APInt &bits) { return integer(bits.popcount()); }

APInt num::clmul(const APInt &a, const APInt &b) {
  unsigned width = a.getBitWidth() + b.getBitWidth();
  APInt result(width, 0);
  if (width == 0)
    return result;
  APInt wide = b.zext(width);
  for (unsigned i = 0; i < a.getBitWidth(); ++i)
    if (a[i])
      result ^= wide.shl(i);
  return result;
}

/// Sign-extends both values to a common width with `extra` spare bits.
static std::pair<APInt, APInt> widen(const APInt &a, const APInt &b,
                                     unsigned extra = 0) {
  unsigned width = std::max(a.getBitWidth(), b.getBitWidth()) + extra;
  return {a.sext(width), b.sext(width)};
}

std::optional<uint64_t> num::asSmall(const APInt &value, uint64_t limit) {
  if (value.isNegative() || value.getActiveBits() > 63)
    return std::nullopt;
  uint64_t result = value.getZExtValue();
  if (result > limit)
    return std::nullopt;
  return result;
}

int num::compare(const APInt &a, const APInt &b) {
  auto [x, y] = widen(a, b);
  return x.slt(y) ? -1 : (x == y ? 0 : 1);
}

bool num::evaluate(Predicate predicate, int order) {
  switch (predicate) {
  case Predicate::eq:
    return order == 0;
  case Predicate::ne:
    return order != 0;
  case Predicate::lt:
    return order < 0;
  case Predicate::le:
    return order <= 0;
  case Predicate::gt:
    return order > 0;
  case Predicate::ge:
    return order >= 0;
  }
  llvm_unreachable("unknown predicate");
}

APInt num::add(const APInt &a, const APInt &b) {
  auto [x, y] = widen(a, b, 1);
  return normalize(x + y);
}

APInt num::sub(const APInt &a, const APInt &b) {
  auto [x, y] = widen(a, b, 1);
  return normalize(x - y);
}

APInt num::mul(const APInt &a, const APInt &b) {
  unsigned width = a.getBitWidth() + b.getBitWidth();
  // A product with a factor of at most 64 bits takes one pass over the other
  // factor.
  const APInt &small = a.getBitWidth() <= b.getBitWidth() ? a : b;
  const APInt &large = &small == &a ? b : a;
  if (small.getBitWidth() <= 64) {
    APInt product = large.sext(width);
    if (small.isNegative()) {
      product.negate();
      product *= small.sext(64).abs().getZExtValue();
    } else {
      product *= small.getZExtValue();
    }
    return normalize(product);
  }
  return normalize(a.sext(width) * b.sext(width));
}

APInt num::neg(const APInt &a) { return sub(APInt(1, 0), a); }

APInt num::absolute(const APInt &a) {
  return normalize(a.sext(a.getBitWidth() + 1).abs());
}

APInt num::gcd(const APInt &a, const APInt &b) {
  auto [x, y] = widen(absolute(a), absolute(b), 1);
  return normalize(llvm::APIntOps::GreatestCommonDivisor(x, y));
}

static bool positive(const APInt &a) { return compare(a, APInt(1, 0)) > 0; }

std::optional<APInt> num::fdiv(const APInt &a, const APInt &b) {
  if (!positive(b))
    return std::nullopt;
  auto [x, y] = widen(a, b, 1);
  return normalize(llvm::APIntOps::RoundingSDiv(x, y, APInt::Rounding::DOWN));
}

std::optional<APInt> num::div(const APInt &a, const APInt &b) {
  std::optional<APInt> q = fdiv(a, b);
  if (!q || compare(mul(*q, b), a) != 0)
    return std::nullopt;
  return q;
}

std::optional<APInt> num::mod(const APInt &a, const APInt &b) {
  std::optional<APInt> q = fdiv(a, b);
  if (!q)
    return std::nullopt;
  return sub(a, mul(b, *q));
}

std::optional<APInt> num::pow(const APInt &a, const APInt &b, unsigned limit) {
  if (b.isNegative())
    return std::nullopt;
  // The result stays small for these bases whatever the exponent.
  if (compare(a, APInt(1, 0)) == 0)
    return b.isZero() ? integer(1) : a;
  if (compare(a, integer(1)) == 0)
    return a;
  if (compare(a, integer(-1)) == 0)
    return b[0] ? a : integer(1);
  std::optional<uint64_t> e = asSmall(b, limit);
  if (!e)
    return std::nullopt;
  // A power of a power of two is a shift, which is exact at its width.
  APInt magnitude = absolute(a);
  if (magnitude.isPowerOf2()) {
    uint64_t shift = uint64_t(magnitude.logBase2()) * *e;
    if (shift + 2 > limit)
      return std::nullopt;
    APInt result = APInt::getOneBitSet(shift + 2, shift);
    if (a.isNegative() && (*e & 1))
      result = neg(result);
    return normalize(result);
  }
  // The magnitude of the result is below 2^(bits * e), where bits is the
  // number of bits of the magnitude of the base.
  uint64_t width = std::max<uint64_t>(
      uint64_t(absolute(a).getActiveBits()) * *e + 1, a.getBitWidth());
  if (width > limit)
    return std::nullopt;
  APInt result(width, 1);
  APInt factor = a.sext(width);
  for (uint64_t i = *e; i; i >>= 1) {
    if (i & 1)
      result *= factor;
    if (i > 1)
      factor *= factor;
  }
  return normalize(result);
}

std::optional<APInt> num::shl(const APInt &a, const APInt &b, unsigned limit) {
  if (b.isNegative())
    return std::nullopt;
  if (compare(a, APInt(1, 0)) == 0)
    return a;
  std::optional<uint64_t> shift = asSmall(b, limit);
  if (!shift)
    return std::nullopt;
  unsigned width = a.getBitWidth() + *shift;
  return normalize(a.sext(width).shl(*shift));
}

std::optional<APInt> num::shr(const APInt &a, const APInt &b) {
  if (b.isNegative())
    return std::nullopt;
  unsigned limit = a.getBitWidth() - 1;
  std::optional<uint64_t> shift = asSmall(b, limit);
  return normalize(a.ashr(shift ? *shift : limit));
}

std::optional<APInt> num::floorLog2(const APInt &a) {
  if (!positive(a))
    return std::nullopt;
  return integer(a.logBase2());
}

std::optional<APInt> num::intExtract(const APInt &a, const APInt &lo,
                                     const APInt &width, unsigned limit) {
  if (lo.isNegative() || width.isNegative())
    return std::nullopt;
  std::optional<uint64_t> w = asSmall(width, limit);
  if (!w)
    return std::nullopt;
  if (*w == 0)
    return APInt::getZeroWidth();
  std::optional<uint64_t> l = asSmall(lo, a.getBitWidth() - 1);
  APInt shifted = l ? a.ashr(*l)
                    : (a.isNegative() ? APInt::getAllOnes(a.getBitWidth())
                                      : APInt(a.getBitWidth(), 0));
  return shifted.sextOrTrunc(*w);
}

std::optional<APInt> num::extract(const APInt &bits, const APInt &lo,
                                  const APInt &width) {
  unsigned size = bits.getBitWidth();
  std::optional<uint64_t> l = asSmall(lo, size);
  std::optional<uint64_t> w = asSmall(width, size);
  if (!l || !w || *l + *w > size)
    return std::nullopt;
  if (*w == 0)
    return APInt::getZeroWidth();
  return bits.extractBits(*w, *l);
}

std::optional<APInt> num::insert(const APInt &bits, const APInt &lo,
                                 const APInt &value) {
  std::optional<uint64_t> l = asSmall(lo, bits.getBitWidth());
  if (!l || *l + value.getBitWidth() > bits.getBitWidth())
    return std::nullopt;
  APInt result = bits;
  if (value.getBitWidth())
    result.insertBits(value, *l);
  return result;
}

std::optional<APInt> num::shift(Shift kind, const APInt &bits,
                                const APInt &amount) {
  if (amount.isNegative())
    return std::nullopt;
  unsigned width = bits.getBitWidth();
  if (width == 0)
    return bits;
  std::optional<uint64_t> small = asSmall(amount, width);
  uint64_t n = small ? *small : width;
  switch (kind) {
  case Shift::Left:
    return n >= width ? APInt(width, 0) : bits.shl(n);
  case Shift::LogicalRight:
    return n >= width ? APInt(width, 0) : bits.lshr(n);
  case Shift::ArithmeticRight:
    return bits.ashr(std::min<uint64_t>(n, width - 1));
  case Shift::RotateRight:
  case Shift::RotateLeft: {
    unsigned w = std::max(amount.getBitWidth(), 64u) + 1;
    uint64_t r = amount.sext(w).urem(APInt(w, width)).getZExtValue();
    return kind == Shift::RotateRight ? bits.rotr(r) : bits.rotl(r);
  }
  }
  llvm_unreachable("unknown shift");
}

std::optional<APInt> num::zeroExtend(const APInt &bits, const APInt &width,
                                     unsigned limit) {
  std::optional<uint64_t> w = asSmall(width, limit);
  if (!w || *w < bits.getBitWidth())
    return std::nullopt;
  return bits.zext(*w);
}

std::optional<APInt> num::signExtend(const APInt &bits, const APInt &width,
                                     unsigned limit) {
  std::optional<uint64_t> w = asSmall(width, limit);
  if (!w || *w < bits.getBitWidth() || bits.getBitWidth() == 0)
    return std::nullopt;
  return bits.sext(*w);
}

std::optional<APInt> num::replicate(const APInt &bits, const APInt &width,
                                    unsigned limit) {
  std::optional<uint64_t> w = asSmall(width, limit);
  unsigned m = bits.getBitWidth();
  if (!w)
    return std::nullopt;
  if (*w == 0)
    return APInt::getZeroWidth();
  if (m == 0 || *w % m != 0)
    return std::nullopt;
  APInt result = bits;
  for (uint64_t i = m; i < *w; i += m)
    result = result.concat(bits);
  return result;
}

APInt num::min(const APInt &a, const APInt &b) {
  return compare(a, b) <= 0 ? a : b;
}

APInt num::max(const APInt &a, const APInt &b) {
  return compare(a, b) >= 0 ? a : b;
}

APInt num::toUInt(const APInt &bits) {
  return normalize(bits.zext(bits.getBitWidth() + 1));
}

std::optional<APInt> num::toSInt(const APInt &bits) {
  if (bits.getBitWidth() == 0)
    return std::nullopt;
  return normalize(bits);
}

Rational num::rational(const APInt &numerator, const APInt &denominator) {
  assert(!denominator.isZero() && "zero denominator");
  APInt n = numerator, d = denominator;
  if (d.isNegative()) {
    n = neg(n);
    d = neg(d);
  }
  APInt divisor = gcd(n, d);
  auto [nw, dw] = widen(n, divisor);
  n = normalize(nw.sdiv(dw));
  auto [dw2, divisor2] = widen(d, divisor);
  d = normalize(dw2.sdiv(divisor2));
  return {n, d};
}

Rational num::add(const Rational &a, const Rational &b) {
  return rational(
      add(mul(a.numerator, b.denominator), mul(b.numerator, a.denominator)),
      mul(a.denominator, b.denominator));
}

Rational num::sub(const Rational &a, const Rational &b) {
  return add(a, neg(b));
}

Rational num::mul(const Rational &a, const Rational &b) {
  return rational(mul(a.numerator, b.numerator),
                  mul(a.denominator, b.denominator));
}

Rational num::neg(const Rational &a) {
  return {neg(a.numerator), a.denominator};
}

std::optional<Rational> num::div(const Rational &a, const Rational &b) {
  if (b.numerator.isZero())
    return std::nullopt;
  return rational(mul(a.numerator, b.denominator),
                  mul(a.denominator, b.numerator));
}

std::optional<Rational> num::pow(const Rational &a, const APInt &b,
                                 unsigned limit) {
  bool negative = b.isNegative();
  if (negative && a.numerator.isZero())
    return std::nullopt;
  APInt magnitude = absolute(b);
  std::optional<APInt> n = pow(a.numerator, magnitude, limit);
  std::optional<APInt> d = pow(a.denominator, magnitude, limit);
  if (!n || !d)
    return std::nullopt;
  if (negative)
    std::swap(n, d);
  return rational(*n, *d);
}

int num::compare(const Rational &a, const Rational &b) {
  if (compare(a.denominator, b.denominator) == 0)
    return compare(a.numerator, b.numerator);
  int sa = compare(a.numerator, integer(0));
  int sb = compare(b.numerator, integer(0));
  if (sa != sb || sa == 0)
    return sa < sb ? -1 : sa > sb ? 1 : 0;
  // A cross product whose factors have two or more bits more than the
  // factors of the other is the larger.
  int64_t left =
      absolute(a.numerator).getActiveBits() + b.denominator.getActiveBits();
  int64_t right =
      absolute(b.numerator).getActiveBits() + a.denominator.getActiveBits();
  if (left > right + 1)
    return sa;
  if (right > left + 1)
    return -sa;
  return compare(mul(a.numerator, b.denominator),
                 mul(b.numerator, a.denominator));
}

APInt num::ilog2(const Rational &a) {
  APInt n = absolute(a.numerator), d = a.denominator;
  int64_t t = static_cast<int64_t>(n.getActiveBits()) -
              static_cast<int64_t>(d.getActiveBits());
  // 2^(t-1) < n/d < 2^(t+1), and the floor is t when n >= d * 2^t.
  unsigned width = std::max(n.getBitWidth(), d.getBitWidth()) +
                   static_cast<unsigned>(t < 0 ? -t : t) + 2;
  APInt x = n.zext(width), y = d.zext(width);
  if (t >= 0)
    y <<= static_cast<unsigned>(t);
  else
    x <<= static_cast<unsigned>(-t);
  return integer(x.uge(y) ? t : t - 1);
}

APInt num::round(const Rational &a, APInt::Rounding rounding) {
  auto [n, d] = widen(a.numerator, a.denominator, 1);
  return normalize(llvm::APIntOps::RoundingSDiv(n, d, rounding));
}

unsigned num::bitWidth(const Rational &a) {
  return std::max(a.numerator.getBitWidth(), a.denominator.getBitWidth());
}

APInt num::drawBetween(const APInt &lo, const APInt &hi,
                       llvm::function_ref<uint64_t()> random) {
  APInt size = add(sub(hi, lo), integer(1));
  if (size.getActiveBits() <= 63)
    return add(lo, integer(static_cast<int64_t>(random() %
                                                size.getZExtValue())));
  switch (random() % 8) {
  case 0:
    return lo;
  case 1:
    return hi;
  }
  // An offset below the size, from 64 more random bits than the size has.
  unsigned bits = size.getActiveBits() + 64;
  APInt draw(bits, 0);
  for (unsigned low = 0; low < bits; low += 64)
    draw.insertBits(APInt(64, random()).trunc(std::min(64u, bits - low)), low);
  APInt offset = draw.urem(size.zextOrTrunc(bits));
  return add(lo, normalize(offset.zext(bits + 1)));
}
