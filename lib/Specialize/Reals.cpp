//===- Reals.cpp - Dynamic reals in the partial evaluator -----------------===//
//
// A real that depends on the instruction is a sign, an unsigned magnitude,
// and an exponent in residual integers. Sums are exact where the width
// allows and rounded to odd otherwise, quotients by values other than powers
// of two are rounded to odd, products are exact, and comparisons, roundings
// to integers, and logarithms read the parts.
//
//===----------------------------------------------------------------------===//

#include "Specializer.h"

using namespace isakit::spec;
using namespace isakit::spec::detail;

/// The widest magnitude of a sum or merge of reals, and the highest exponent
/// that a rounding of a real to an integer accepts.
constexpr unsigned kMaxRealWidth = 4096;

/// The widest exact sum of reals. A wider sum is rounded to odd.
constexpr unsigned kMaxExactSum = 128;

namespace {
/// A static dyadic rational, with an odd magnitude unless it is zero.
struct StaticReal {
  bool negative;
  APInt magnitude;
  APInt exponent;
};
} // namespace

static std::optional<StaticReal> staticReal(const num::Rational &r) {
  const APInt &d = r.denominator;
  if (d.isNegative() || !d.isPowerOf2())
    return std::nullopt;
  APInt n = num::absolute(r.numerator);
  APInt magnitude = n.zextOrTrunc(std::max(1u, n.getActiveBits()));
  if (magnitude.isZero())
    return StaticReal{false, APInt(1, 0), num::integer(0)};
  unsigned zeros = magnitude.countr_zero();
  magnitude.lshrInPlace(zeros);
  magnitude = magnitude.trunc(std::max(1u, magnitude.getActiveBits()));
  int64_t exponent =
      static_cast<int64_t>(zeros) - static_cast<int64_t>(d.logBase2());
  return StaticReal{r.numerator.isNegative(), magnitude,
                    num::integer(exponent)};
}

/// Returns the parts of a real, emitting the magnitude of a static one.
std::optional<RealParts> Specializer::realParts(Path &p, const PValue &v,
                                                Location loc) {
  if (v.kind == PValue::Kind::Real)
    return *v.real;
  if (!v.isStatic() || v.value.getKind() != RuntimeValue::Kind::Real) {
    fail(loc, "real of unknown value");
    return std::nullopt;
  }
  std::optional<StaticReal> s = staticReal(v.value.getReal());
  if (!s) {
    fail(loc, "a real that is not a dyadic rational");
    return std::nullopt;
  }
  RealParts parts;
  parts.sign = PValue::of(RuntimeValue::boolean(s->negative));
  parts.magnitude = constant(p, s->magnitude, loc);
  parts.exponent = PValue::of(RuntimeValue::integer(s->exponent));
  return parts;
}

/// Returns a real of its parts, which is static when every part is.
PValue Specializer::realValue(RealParts parts) {
  auto c = parts.magnitude.getDefiningOp<hw::ConstantOp>();
  if (c && parts.sign.isStatic() && parts.exponent.isStatic() &&
      parts.precision == 0)
    return PValue::of(
        RuntimeValue::real(dyadic(parts.sign.value.getBool(), c.getValue(),
                                  parts.exponent.value.getInt())));
  PValue v;
  v.kind = PValue::Kind::Real;
  v.real = std::make_shared<const RealParts>(std::move(parts));
  return v;
}

/// Returns whether a magnitude is the constant one, so that its real is a
/// power of two.
static bool isPowerOfTwo(const RealParts &r) {
  auto c = r.magnitude.getDefiningOp<hw::ConstantOp>();
  return c && c.getValue().isOne();
}

static bool isZero(const RealParts &r) {
  auto c = r.magnitude.getDefiningOp<hw::ConstantOp>();
  return c && c.getValue().isZero();
}

/// Returns an integer as a real.
std::optional<RealParts> Specializer::realFromInt(Path &p, const PValue &x,
                                                  Location loc) {
  Interval r = *rangeOf(x);
  unsigned width = std::max({1u, num::absolute(r.lo).getActiveBits(),
                             num::absolute(r.hi).getActiveBits()});
  unsigned w = std::max(widthOf(r), width);
  Value v = intAt(p, x, w, loc);
  if (!v)
    return std::nullopt;
  OpBuilder b = at(p);
  RealParts parts;
  parts.exponent = PValue::of(RuntimeValue::integer(num::integer(0)));
  if (!r.lo.isNegative()) {
    parts.sign = PValue::of(RuntimeValue::boolean(false));
    parts.magnitude = zextTo(p, v, width, loc);
    return parts;
  }
  Value zero = constant(p, APInt(w, 0), loc);
  Value negative =
      comb::ICmpOp::create(b, loc, comb::ICmpPredicate::slt, v, zero);
  Value minus = comb::SubOp::create(b, loc, zero, v);
  Value magnitude = arith::SelectOp::create(b, loc, negative, minus, v);
  parts.sign = r.hi.isNegative() ? PValue::of(RuntimeValue::boolean(true))
                                 : PValue::dynamic(Dyn{negative, {}, {}});
  parts.magnitude = zextTo(p, magnitude, width, loc);
  return parts;
}

/// Returns the sum of two reals, exact when it is narrow and otherwise
/// rounded to odd.
std::optional<RealParts> Specializer::realAdd(Path &p, const RealParts &a,
                                              const RealParts &b,
                                              Location loc) {
  if (isZero(a))
    return b;
  if (isZero(b))
    return a;
  // A real rounded to odd plus an exact real whose last bit lies above its
  // last bit is the rounding to odd of the exact sum at the same bit.
  if (a.precision || b.precision) {
    const RealParts &rounded = a.precision ? a : b;
    const RealParts &other = a.precision ? b : a;
    if (other.precision || num::compare(rangeOf(other.exponent)->lo,
                                        num::add(rangeOf(rounded.exponent)->hi,
                                                 num::integer(1))) < 0) {
      fail(loc, "a sum of a real rounded to odd that may differ from the "
                "rounding of the exact sum");
      return std::nullopt;
    }
    // The sum is computed relative to the last bit of the rounded real, so
    // that the last bit of its magnitude is that bit.
    PValue zero = PValue::of(RuntimeValue::integer(num::integer(0)));
    RealParts x = rounded, y = other;
    x.precision = 0;
    x.exponent = zero;
    y.exponent = addInts(p, other.exponent, rounded.exponent,
                         /*subtract=*/true, loc);
    std::optional<RealParts> sum = realAddExact(p, x, y, loc);
    if (!sum)
      return std::nullopt;
    sum->exponent = rounded.exponent;
    sum->precision = rounded.precision;
    sum->normalized = false;
    return sum;
  }
  Interval ea = *rangeOf(a.exponent), eb = *rangeOf(b.exponent);
  APInt low = minOf(ea.lo, eb.lo);
  APInt total = num::max(
      num::add(num::sub(ea.hi, low),
               num::integer(a.magnitude.getType().getIntOrFloatBitWidth())),
      num::add(num::sub(eb.hi, low),
               num::integer(b.magnitude.getType().getIntOrFloatBitWidth())));
  if (num::compare(total, num::integer(kMaxExactSum)) > 0)
    return realAddOdd(p, a, b, loc);
  return realAddExact(p, a, b, loc);
}

/// Returns the exact sum of two exact reals.
std::optional<RealParts> Specializer::realAddExact(Path &p, const RealParts &a,
                                                   const RealParts &b,
                                                   Location loc) {
  if (isZero(a))
    return b;
  if (isZero(b))
    return a;
  Interval ea = *rangeOf(a.exponent), eb = *rangeOf(b.exponent);
  APInt low = minOf(ea.lo, eb.lo);
  unsigned wa = a.magnitude.getType().getIntOrFloatBitWidth();
  unsigned wb = b.magnitude.getType().getIntOrFloatBitWidth();
  APInt spanA = num::sub(ea.hi, low), spanB = num::sub(eb.hi, low);
  APInt total = num::max(num::add(spanA, num::integer(wa)),
                         num::add(spanB, num::integer(wb)));
  if (num::compare(total, num::integer(kMaxRealWidth)) > 0) {
    fail(loc, "an exact sum of reals wider than " + Twine(kMaxRealWidth) +
                  " bits, with exponents in [" +
                  llvm::toString(ea.lo, 10, true) + ", " +
                  llvm::toString(ea.hi, 10, true) + "] and [" +
                  llvm::toString(eb.lo, 10, true) + ", " +
                  llvm::toString(eb.hi, 10, true) + "]");
    return std::nullopt;
  }
  unsigned width = total.getZExtValue() + 1;
  PValue lowValue = PValue::of(RuntimeValue::integer(low));
  auto aligned = [&](const RealParts &r) -> Value {
    Value m = zextTo(p, r.magnitude, width, loc);
    PValue shift = addInts(p, r.exponent, lowValue, /*subtract=*/true, loc);
    if (shift.isStatic() && shift.value.getInt().isZero())
      return m;
    Value amount = shiftAmount(p, shift, width, loc);
    OpBuilder bld = at(p);
    return comb::ShlOp::create(bld, loc, m, amount);
  };
  Value x = aligned(a), y = aligned(b);
  OpBuilder bld = at(p);
  RealParts result;
  result.exponent = lowValue;
  if (a.sign.isStatic() && b.sign.isStatic() &&
      a.sign.value.getBool() == b.sign.value.getBool()) {
    result.sign = a.sign;
    result.magnitude = comb::AddOp::create(bld, loc, x, y);
    return result;
  }
  Value sum = comb::AddOp::create(bld, loc, x, y);
  Value ge = comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::uge, x, y);
  Value xy = comb::SubOp::create(bld, loc, x, y);
  Value yx = comb::SubOp::create(bld, loc, y, x);
  Value difference = arith::SelectOp::create(bld, loc, ge, xy, yx);
  Value sa = boolAt(p, a.sign, loc), sb = boolAt(p, b.sign, loc);
  Value differenceSign = arith::SelectOp::create(bld, loc, ge, sa, sb);
  if (a.sign.isStatic() && b.sign.isStatic()) {
    result.magnitude = difference;
    result.sign = PValue::dynamic(Dyn{differenceSign, {}, {}});
    return result;
  }
  Value same = comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::eq, sa, sb);
  result.magnitude = arith::SelectOp::create(bld, loc, same, sum, difference);
  result.sign = PValue::dynamic(
      Dyn{arith::SelectOp::create(bld, loc, same, sa, differenceSign), {}, {}});
  return result;
}

/// Returns the product of two reals.
std::optional<RealParts> Specializer::realMul(Path &p, const RealParts &a,
                                              const RealParts &b,
                                              Location loc) {
  // A product with one is the other factor.
  auto isOne = [](const RealParts &r) {
    return isPowerOfTwo(r) && r.exponent.isStatic() &&
           r.exponent.value.getInt().isZero() && r.sign.isStatic() &&
           !r.sign.value.getBool();
  };
  if (isOne(a))
    return b;
  if (isOne(b))
    return a;
  RealParts result;
  if (a.sign.isStatic() && b.sign.isStatic()) {
    result.sign = PValue::of(RuntimeValue::boolean(a.sign.value.getBool() !=
                                                   b.sign.value.getBool()));
  } else {
    OpBuilder bld = at(p);
    result.sign = PValue::dynamic(
        Dyn{comb::XorOp::create(bld, loc, boolAt(p, a.sign, loc),
                                boolAt(p, b.sign, loc)),
            {},
            {}});
  }
  if (isZero(a) || isZero(b)) {
    result.magnitude = constant(p, APInt(1, 0), loc);
    result.exponent = PValue::of(RuntimeValue::integer(num::integer(0)));
    return result;
  }
  result.exponent = addInts(p, a.exponent, b.exponent, false, loc);
  // A power of two scales the other factor, which keeps a rounding to odd.
  if (isPowerOfTwo(a) || isPowerOfTwo(b)) {
    const RealParts &other = isPowerOfTwo(a) ? b : a;
    result.magnitude = other.magnitude;
    result.precision = other.precision;
    result.normalized = other.normalized;
    return result;
  }
  if (a.precision || b.precision) {
    fail(loc, "a product of a real that is rounded to odd");
    return std::nullopt;
  }
  unsigned width = a.magnitude.getType().getIntOrFloatBitWidth() +
                   b.magnitude.getType().getIntOrFloatBitWidth();
  OpBuilder bld = at(p);
  result.magnitude =
      comb::MulOp::create(bld, loc, zextTo(p, a.magnitude, width, loc),
                          zextTo(p, b.magnitude, width, loc));
  return result;
}

/// Returns the highest set bit of the magnitude of a nonzero real.
PValue Specializer::highestBit(Path &p, const RealParts &r, Location loc) {
  if (r.normalized)
    return PValue::of(RuntimeValue::integer(
        num::integer(r.magnitude.getType().getIntOrFloatBitWidth() - 1)));
  return highestBit(p, r.magnitude, loc);
}

/// Rounds the real `(-1)^sign * (magnitude + f) * 2^lsb` to odd at
/// `precision` significant bits, where `f` is in `(0, 1)` when `sticky` is set
/// and zero otherwise. A magnitude with fewer significant bits than the
/// precision must come with a clear sticky bit.
RealParts Specializer::roundToOdd(Path &p, PValue sign, Value magnitude,
                                  Value sticky, PValue lsb, unsigned precision,
                                  Location loc) {
  unsigned w = magnitude.getType().getIntOrFloatBitWidth();
  unsigned width = std::max(w, precision) + 1;
  Value x = zextTo(p, magnitude, width, loc);
  PValue highest = highestBit(p, magnitude, loc);
  // The shift that puts the highest set bit at the top of the precision,
  // right when positive with the bits shifted out kept as a sticky bit.
  PValue shift =
      addInts(p, highest,
              PValue::of(RuntimeValue::integer(num::integer(precision - 1))),
              /*subtract=*/true, loc);
  PValue zero = PValue::of(RuntimeValue::integer(num::integer(0)));
  PValue right = maxInts(p, shift, zero, true, loc);
  PValue left = maxInts(p, addInts(p, zero, shift, /*subtract=*/true, loc),
                        zero, true, loc);
  Value amountRight = shiftAmount(p, right, width, loc);
  Value amountLeft = shiftAmount(p, left, width, loc);
  OpBuilder b = at(p);
  Value ones = constant(p, APInt::getAllOnes(width), loc);
  Value dropped = comb::ICmpOp::create(
      b, loc, comb::ICmpPredicate::ne,
      comb::AndOp::create(
          b, loc, x,
          comb::createOrFoldNot(
              b, loc, comb::ShlOp::create(b, loc, ones, amountRight))),
      constant(p, APInt(width, 0), loc));
  Value shifted = comb::ShlOp::create(
      b, loc, comb::ShrUOp::create(b, loc, x, amountRight), amountLeft);
  Value odd = comb::OrOp::create(b, loc, dropped, sticky);
  Value top =
      comb::ExtractOp::create(b, loc, b.getIntegerType(precision), shifted, 0);
  RealParts r;
  r.sign = sign;
  r.magnitude =
      comb::OrOp::create(b, loc, top, comb::createZExt(b, loc, odd, precision));
  r.exponent = addInts(p, lsb, shift, false, loc);
  r.precision = precision;
  r.normalized = true;
  return r;
}

/// Returns the sum of two exact reals rounded to odd. The operands are
/// normalized, the one with the higher leading bit is placed at the top of a
/// window with room for the precision and three more bits, and the bits of the
/// other operand that fall below the window become a sticky bit, which is
/// exact enough since a cancellation of more than one bit leaves no bit
/// below the window.
std::optional<RealParts> Specializer::realAddOdd(Path &p, const RealParts &a,
                                                 const RealParts &b,
                                                 Location loc) {
  unsigned w = std::max(a.magnitude.getType().getIntOrFloatBitWidth(),
                        b.magnitude.getType().getIntOrFloatBitWidth());
  unsigned precision = w + 4;
  unsigned window = w + precision + 3;
  // Each operand with its highest bit at the top of `w` bits, the exponent
  // of that bit, and whether it is zero.
  auto normalize = [&](const RealParts &r) -> std::tuple<Value, PValue, Value> {
    Value m = zextTo(p, r.magnitude, w, loc);
    PValue highest = highestBit(p, m, loc);
    PValue up =
        addInts(p, PValue::of(RuntimeValue::integer(num::integer(w - 1))),
                highest, /*subtract=*/true, loc);
    OpBuilder bld = at(p);
    Value shifted = comb::ShlOp::create(
        bld, loc, m,
        shiftAmount(p,
                    maxInts(p, up,
                            PValue::of(RuntimeValue::integer(num::integer(0))),
                            true, loc),
                    w, loc));
    Value zero = comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::eq, m,
                                      constant(p, APInt(w, 0), loc));
    return {shifted, addInts(p, r.exponent, highest, false, loc), zero};
  };
  auto [ma, ea, za] = normalize(a);
  auto [mb, eb, zb] = normalize(b);
  Interval ra = *rangeOf(ea), rb = *rangeOf(eb);
  unsigned ew = std::max(widthOf(ra), widthOf(rb));
  Value xa = intAt(p, ea, ew, loc), xb = intAt(p, eb, ew, loc);
  OpBuilder bld = at(p);
  // The larger operand is b when a is zero, or when b is not zero and has
  // the higher leading bit.
  Value bHigher =
      comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::sgt, xb, xa);
  Value swap = comb::OrOp::create(
      bld, loc, za,
      comb::AndOp::create(bld, loc, comb::createOrFoldNot(bld, loc, zb),
                          bHigher));
  Value big = arith::SelectOp::create(bld, loc, swap, mb, ma);
  Value small = arith::SelectOp::create(bld, loc, swap, ma, mb);
  Value bigExponent = arith::SelectOp::create(bld, loc, swap, xb, xa);
  Value smallExponent = arith::SelectOp::create(bld, loc, swap, xa, xb);
  Interval er = hull(ra, rb);
  PValue high = intValue(bigExponent, er), low = intValue(smallExponent, er);
  PValue distance =
      maxInts(p, addInts(p, high, low, /*subtract=*/true, loc),
              PValue::of(RuntimeValue::integer(num::integer(0))), true, loc);
  unsigned width = window + 2;
  Value placedBig =
      comb::ShlOp::create(bld, loc, zextTo(p, big, width, loc),
                          constant(p, APInt(width, window - w + 1), loc));
  Value placedSmall =
      comb::ShlOp::create(bld, loc, zextTo(p, small, width, loc),
                          constant(p, APInt(width, window - w + 1), loc));
  Value amount = shiftAmount(p, distance, width, loc);
  Value ones = constant(p, APInt::getAllOnes(width), loc);
  Value sticky = comb::ICmpOp::create(
      bld, loc, comb::ICmpPredicate::ne,
      comb::AndOp::create(
          bld, loc, placedSmall,
          comb::createOrFoldNot(bld, loc,
                                comb::ShlOp::create(bld, loc, ones, amount))),
      constant(p, APInt(width, 0), loc));
  Value aligned = comb::OrOp::create(
      bld, loc, comb::ShrUOp::create(bld, loc, placedSmall, amount),
      comb::createZExt(bld, loc, sticky, width));
  Value sa = boolAt(p, a.sign, loc), sb = boolAt(p, b.sign, loc);
  Value bigSign = arith::SelectOp::create(bld, loc, swap, sb, sa);
  Value smallSign = arith::SelectOp::create(bld, loc, swap, sa, sb);
  Value same = comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::eq, bigSign,
                                    smallSign);
  Value sum = comb::AddOp::create(bld, loc, placedBig, aligned);
  Value ge = comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::uge, placedBig,
                                  aligned);
  Value difference = arith::SelectOp::create(
      bld, loc, ge, comb::SubOp::create(bld, loc, placedBig, aligned),
      comb::SubOp::create(bld, loc, aligned, placedBig));
  Value magnitude = arith::SelectOp::create(bld, loc, same, sum, difference);
  Value sign = arith::SelectOp::create(
      bld, loc, same, bigSign,
      arith::SelectOp::create(bld, loc, ge, bigSign, smallSign));
  // The last bit of the window lies `window` bits below the leading bit of
  // the larger operand.
  PValue lsb =
      addInts(p, high, PValue::of(RuntimeValue::integer(num::integer(window))),
              /*subtract=*/true, loc);
  return roundToOdd(p, PValue::dynamic(Dyn{sign, {}, {}}), magnitude,
                    constant(p, APInt(1, 0), loc), lsb, precision, loc);
}

/// Returns the quotient of two exact reals rounded to odd.
std::optional<RealParts> Specializer::realDivOdd(Path &p, const RealParts &a,
                                                 const RealParts &b,
                                                 Location loc) {
  if (a.precision || b.precision) {
    fail(loc, "a quotient of a real that is rounded to odd");
    return std::nullopt;
  }
  unsigned wa = a.magnitude.getType().getIntOrFloatBitWidth();
  unsigned wb = b.magnitude.getType().getIntOrFloatBitWidth();
  unsigned precision = std::max(wa, wb) + 4;
  // The dividend shifted so that the quotient has more bits than the
  // precision, and the remainder as the sticky bit.
  unsigned shift = precision + wb;
  unsigned width = wa + shift;
  OpBuilder bld = at(p);
  Value n = comb::ShlOp::create(bld, loc, zextTo(p, a.magnitude, width, loc),
                                constant(p, APInt(width, shift), loc));
  Value d = zextTo(p, b.magnitude, width, loc);
  Value quotient = comb::DivUOp::create(bld, loc, n, d);
  Value remainder = comb::ModUOp::create(bld, loc, n, d);
  Value sticky =
      comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::ne, remainder,
                           constant(p, APInt(width, 0), loc));
  PValue sign;
  if (a.sign.isStatic() && b.sign.isStatic())
    sign = PValue::of(RuntimeValue::boolean(a.sign.value.getBool() !=
                                            b.sign.value.getBool()));
  else
    sign = PValue::dynamic(
        Dyn{comb::XorOp::create(bld, loc, boolAt(p, a.sign, loc),
                                boolAt(p, b.sign, loc)),
            {},
            {}});
  PValue lsb =
      addInts(p, addInts(p, a.exponent, b.exponent, /*subtract=*/true, loc),
              PValue::of(RuntimeValue::integer(num::integer(shift))),
              /*subtract=*/true, loc);
  return roundToOdd(p, sign, quotient, sticky, lsb, precision, loc);
}

/// Returns a real rounded to an integer, toward minus infinity, plus
/// infinity, or zero.
PValue Specializer::realRound(Path &p, const RealParts &x,
                              APInt::Rounding rounding, Location loc) {
  Interval e = *rangeOf(x.exponent);
  if (x.precision && num::compare(e.hi, num::integer(-1)) > 0) {
    fail(loc, "a rounding to an integer of a real rounded to odd whose last "
              "bit may lie at or above the units");
    return PValue::of(RuntimeValue());
  }
  unsigned w = x.magnitude.getType().getIntOrFloatBitWidth();
  APInt up = num::max(e.hi, num::integer(0));
  if (num::compare(up, num::integer(kMaxRealWidth)) > 0) {
    // A constant magnitude with an exponent of few values is split on the
    // exponent, which makes the real static.
    if (x.magnitude.getDefiningOp<hw::ConstantOp>() && x.sign.isStatic() &&
        x.exponent.kind == PValue::Kind::Dynamic && x.exponent.dyn->residual &&
        fewValues(x.exponent, e)) {
      splitRequest = {x.exponent, e};
      return PValue::of(RuntimeValue());
    }
    fail(loc, "a rounding to an integer of a real wider than " +
                  Twine(kMaxRealWidth) + " bits");
    return PValue::of(RuntimeValue());
  }
  unsigned width = w + up.getZExtValue() + 1;
  Value m = zextTo(p, x.magnitude, width, loc);
  OpBuilder b = at(p);
  // The magnitude rounded toward zero, and whether bits below the units were
  // dropped.
  Value truncated, dropped;
  Value no = constant(p, APInt(1, 0), loc);
  PValue minus = addInts(p, PValue::of(RuntimeValue::integer(num::integer(0))),
                         x.exponent, /*subtract=*/true, loc);
  auto right = [&]() -> std::pair<Value, Value> {
    PValue clamped = minus;
    Interval r = *rangeOf(minus);
    if (r.lo.isNegative()) {
      Value s = intAt(p, minus, widthOf(r), loc);
      Value zero = constant(p, APInt(widthOf(r), 0), loc);
      Value neg =
          comb::ICmpOp::create(b, loc, comb::ICmpPredicate::slt, s, zero);
      clamped = intValue(arith::SelectOp::create(b, loc, neg, zero, s),
                         {num::integer(0), num::max(r.hi, num::integer(0))});
    }
    Value amount = shiftAmount(p, clamped, width, loc);
    Value t = comb::ShrUOp::create(b, loc, m, amount);
    Value ones = constant(p, APInt::getAllOnes(width), loc);
    Value mask = comb::createOrFoldNot(
        b, loc, comb::ShlOp::create(b, loc, ones, amount));
    Value low = comb::AndOp::create(b, loc, m, mask);
    Value d = comb::ICmpOp::create(b, loc, comb::ICmpPredicate::ne, low,
                                   constant(p, APInt(width, 0), loc));
    return {t, d};
  };
  auto left = [&]() -> Value {
    PValue clamped = x.exponent;
    if (e.lo.isNegative()) {
      Value s = intAt(p, x.exponent, widthOf(e), loc);
      Value zero = constant(p, APInt(widthOf(e), 0), loc);
      Value neg =
          comb::ICmpOp::create(b, loc, comb::ICmpPredicate::slt, s, zero);
      clamped = intValue(arith::SelectOp::create(b, loc, neg, zero, s),
                         {num::integer(0), up});
    }
    return comb::ShlOp::create(b, loc, m, shiftAmount(p, clamped, width, loc));
  };
  if (!e.lo.isNegative()) {
    truncated = left();
    dropped = no;
  } else if (!num::compare(e.hi, num::integer(0)) || e.hi.isNegative()) {
    std::tie(truncated, dropped) = right();
  } else {
    auto [t, d] = right();
    Value l = left();
    Value s = intAt(p, x.exponent, widthOf(e), loc);
    Value nonnegative =
        comb::ICmpOp::create(b, loc, comb::ICmpPredicate::sge, s,
                             constant(p, APInt(widthOf(e), 0), loc));
    truncated = arith::SelectOp::create(b, loc, nonnegative, l, t);
    dropped = arith::SelectOp::create(b, loc, nonnegative, no, d);
  }
  // The magnitude of the result, and the result with its sign.
  Value sign = boolAt(p, x.sign, loc);
  Value increment;
  if (rounding == APInt::Rounding::DOWN)
    increment = comb::AndOp::create(b, loc, sign, dropped);
  else if (rounding == APInt::Rounding::UP)
    increment = comb::AndOp::create(b, loc, comb::createOrFoldNot(b, loc, sign),
                                    dropped);
  else
    increment = no;
  unsigned out = width + 1;
  Value magnitude =
      comb::AddOp::create(b, loc, zextTo(p, truncated, out, loc),
                          comb::createZExt(b, loc, increment, out));
  Value negated =
      comb::SubOp::create(b, loc, constant(p, APInt(out, 0), loc), magnitude);
  Value value = arith::SelectOp::create(b, loc, sign, negated, magnitude);
  APInt bound = APInt::getAllOnes(width).zext(out + 1);
  Interval range{num::neg(num::normalize(bound)), num::normalize(bound)};
  return intValue(value, range);
}

/// Returns the comparison of two reals.
PValue Specializer::realCompare(Path &p, ap::Predicate predicate,
                                const RealParts &a, const RealParts &b,
                                Location loc) {
  // A real rounded to odd lies strictly between the two multiples of twice
  // its last bit around the exact real, at their midpoint, so it compares
  // with a static value as the exact real does unless that value lies
  // strictly between them too. No value does when its last bit lies above
  // the last bit of the rounded value. Nor does a value whose significant
  // bits span at most `w - 1` bits when the magnitude of `w` bits has its
  // highest bit set, since such a value cannot be within one last bit of the
  // rounded value without being it, and it is shorter than the rounded value.
  auto safe = [&](const RealParts &rounded, const RealParts &other) {
    if (isZero(other))
      return true;
    auto c = other.magnitude.getDefiningOp<hw::ConstantOp>();
    if (!c || !other.exponent.isStatic() || other.precision)
      return false;
    const APInt &k = c.getValue();
    unsigned span = k.getActiveBits() - k.countr_zero();
    unsigned w = rounded.magnitude.getType().getIntOrFloatBitWidth();
    if (rounded.normalized && span < w)
      return true;
    Interval e = *rangeOf(rounded.exponent);
    return num::compare(num::add(other.exponent.value.getInt(),
                                 num::integer(k.countr_zero())),
                        num::add(e.hi, num::integer(1))) >= 0;
  };
  // A static real whose magnitude exceeds every value of the other real
  // decides the comparison.
  auto bound = [&](const RealParts &r) {
    return num::add(
        rangeOf(r.exponent)->hi,
        num::integer(r.magnitude.getType().getIntOrFloatBitWidth()));
  };
  auto large = [&](const RealParts &c, const RealParts &other) {
    auto k = c.magnitude.getDefiningOp<hw::ConstantOp>();
    if (!k || k.getValue().isZero() || !c.exponent.isStatic() ||
        !c.sign.isStatic())
      return false;
    APInt low = num::add(c.exponent.value.getInt(),
                         num::integer(k.getValue().getActiveBits() - 1));
    return num::compare(low, bound(other)) >= 0;
  };
  if (large(b, a) || large(a, b)) {
    // With |a| < |b|, a < b exactly when b is positive.
    bool bigIsB = large(b, a);
    bool bigNegative = bigIsB ? b.sign.value.getBool() : a.sign.value.getBool();
    bool less = bigIsB ? !bigNegative : bigNegative;
    bool r = false;
    switch (predicate) {
    case ap::Predicate::eq:
      r = false;
      break;
    case ap::Predicate::ne:
      r = true;
      break;
    case ap::Predicate::lt:
    case ap::Predicate::le:
      r = less;
      break;
    case ap::Predicate::gt:
    case ap::Predicate::ge:
      r = !less;
      break;
    }
    return PValue::of(RuntimeValue::boolean(r));
  }
  if ((a.precision && !safe(a, b)) || (b.precision && !safe(b, a))) {
    fail(loc, "a comparison of a real rounded to odd that may differ from "
              "the comparison of the exact real");
    return PValue::of(RuntimeValue());
  }
  OpBuilder bld = at(p);
  // Whether a is less than b, and whether they are equal.
  Value negative, zero;
  // A normalized real compares with a static real by the positions of their
  // highest set bits and then by their magnitudes, without aligning them.
  auto isConstant = [](const RealParts &r) {
    return r.magnitude.getDefiningOp<hw::ConstantOp>() &&
           r.exponent.isStatic() && r.sign.isStatic() && !r.precision &&
           !isZero(r);
  };
  for (bool flip : {false, true}) {
    const RealParts &n = flip ? b : a, &c = flip ? a : b;
    if (negative || !n.normalized || !isConstant(c))
      continue;
    APInt k = c.magnitude.getDefiningOp<hw::ConstantOp>().getValue();
    unsigned tz = k.countr_zero();
    APInt core = k.lshr(tz);
    unsigned span = core.getActiveBits();
    unsigned w = n.magnitude.getType().getIntOrFloatBitWidth();
    if (span > w)
      continue;
    // The highest bit of c lies where that of n lies when the exponent of n
    // is `level`.
    APInt level =
        num::sub(num::add(c.exponent.value.getInt(), num::integer(tz + span)),
                 num::integer(w));
    Interval en = *rangeOf(n.exponent);
    unsigned ew = std::max(widthOf(en), widthOf({level, level}));
    Value e = intAt(p, n.exponent, ew, loc);
    Value l = constant(p, level.sextOrTrunc(ew), loc);
    Value aligned = constant(p, core.zextOrTrunc(w).shl(w - span), loc);
    Value levelled =
        comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::eq, e, l);
    Value smaller = comb::OrOp::create(
        bld, loc,
        comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::slt, e, l),
        comb::AndOp::create(bld, loc, levelled,
                            comb::ICmpOp::create(bld, loc,
                                                 comb::ICmpPredicate::ult,
                                                 n.magnitude, aligned)));
    Value same = comb::AndOp::create(
        bld, loc, levelled,
        comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::eq, n.magnitude,
                             aligned));
    Value nothing =
        comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::eq, n.magnitude,
                             constant(p, APInt(w, 0), loc));
    bool cNegative = c.sign.value.getBool();
    Value nNegative = boolAt(p, n.sign, loc);
    Value sameSign =
        comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::eq, nNegative,
                             constant(p, APInt(1, cNegative), loc));
    // Between reals of one sign, the negative one of the larger magnitude
    // is the smaller.
    Value smallerAmongSign =
        cNegative ? comb::createOrFoldNot(
                        bld, loc, comb::OrOp::create(bld, loc, smaller, same))
                  : smaller;
    Value less = arith::SelectOp::create(
        bld, loc, nothing, constant(p, APInt(1, !cNegative), loc),
        arith::SelectOp::create(bld, loc, sameSign, smallerAmongSign,
                                nNegative));
    zero =
        comb::AndOp::create(bld, loc, comb::createOrFoldNot(bld, loc, nothing),
                            comb::AndOp::create(bld, loc, sameSign, same));
    negative = flip ? comb::createOrFoldNot(
                          bld, loc, comb::OrOp::create(bld, loc, less, zero))
                    : less;
  }
  if (!negative) {
    RealParts d = a;
    if (!isZero(b)) {
      RealParts negated = b;
      negated.sign = notBool(p, b.sign, loc);
      // The difference of a rounded real and a static value is computed
      // exactly, which keeps its sign and whether it is zero.
      RealParts x = a, y = negated;
      x.precision = y.precision = 0;
      std::optional<RealParts> diff = realAddExact(p, x, y, loc);
      if (!diff)
        return PValue::of(RuntimeValue());
      d = *diff;
    }
    unsigned w = d.magnitude.getType().getIntOrFloatBitWidth();
    zero = comb::ICmpOp::create(bld, loc, comb::ICmpPredicate::eq, d.magnitude,
                                constant(p, APInt(w, 0), loc));
    negative = comb::AndOp::create(bld, loc, boolAt(p, d.sign, loc),
                                   comb::createOrFoldNot(bld, loc, zero));
  }
  Value r;
  switch (predicate) {
  case ap::Predicate::eq:
    r = zero;
    break;
  case ap::Predicate::ne:
    r = comb::createOrFoldNot(bld, loc, zero);
    break;
  case ap::Predicate::lt:
    r = negative;
    break;
  case ap::Predicate::le:
    r = comb::OrOp::create(bld, loc, negative, zero);
    break;
  case ap::Predicate::gt:
    r = comb::createOrFoldNot(bld, loc,
                              comb::OrOp::create(bld, loc, negative, zero));
    break;
  case ap::Predicate::ge:
    r = comb::createOrFoldNot(bld, loc, negative);
    break;
  }
  return PValue::dynamic(Dyn{r, {}, {}});
}

/// Evaluates an operation on reals with a dynamic operand.
bool Specializer::realOp(Path &p, Operation &op, ArrayRef<PValue> operands) {
  Location loc = op.getLoc();
  auto result = [&](std::optional<RealParts> r) {
    if (!r)
      return false;
    set(p, op.getResult(0), realValue(std::move(*r)));
    return !failed;
  };
  auto parts = [&](unsigned i) { return realParts(p, operands[i], loc); };
  if (isa<ap::RealFromIntOp>(op))
    return result(realFromInt(p, operands[0], loc));
  if (isa<ap::RealNegOp>(op)) {
    std::optional<RealParts> a = parts(0);
    if (!a)
      return false;
    a->sign = notBool(p, a->sign, loc);
    return result(a);
  }
  if (isa<ap::RealAddOp, ap::RealSubOp>(op)) {
    std::optional<RealParts> a = parts(0), b = parts(1);
    if (!a || !b)
      return false;
    if (isa<ap::RealSubOp>(op))
      b->sign = notBool(p, b->sign, loc);
    return result(realAdd(p, *a, *b, loc));
  }
  if (isa<ap::RealMulOp>(op)) {
    std::optional<RealParts> a = parts(0), b = parts(1);
    if (!a || !b)
      return false;
    return result(realMul(p, *a, *b, loc));
  }
  if (isa<ap::RealDivOp>(op)) {
    std::optional<RealParts> a = parts(0), b = parts(1);
    if (!a || !b)
      return false;
    if (!isPowerOfTwo(*b))
      return result(realDivOdd(p, *a, *b, loc));
    RealParts r = *a;
    if (a->sign.isStatic() && b->sign.isStatic()) {
      r.sign = PValue::of(RuntimeValue::boolean(a->sign.value.getBool() !=
                                                b->sign.value.getBool()));
    } else {
      OpBuilder bld = at(p);
      r.sign = PValue::dynamic(
          Dyn{comb::XorOp::create(bld, loc, boolAt(p, a->sign, loc),
                                  boolAt(p, b->sign, loc)),
              {},
              {}});
    }
    r.exponent = addInts(p, a->exponent, b->exponent, /*subtract=*/true, loc);
    return result(r);
  }
  if (isa<ap::RealPowOp>(op)) {
    const PValue &k = operands[1];
    std::optional<RealParts> a = parts(0);
    if (!a)
      return false;
    if (k.isStatic()) {
      const APInt &kv = k.value.getInt();
      std::optional<int64_t> n;
      if (!kv.isNegative() && kv.getActiveBits() <= 4)
        n = kv.getZExtValue();
      if (!n || *n > 8) {
        fail(loc, "a power of a dynamic real with an exponent that is not a "
                  "small natural number");
        return false;
      }
      RealParts r;
      r.sign = PValue::of(RuntimeValue::boolean(false));
      r.magnitude = constant(p, APInt(1, 1), loc);
      r.exponent = PValue::of(RuntimeValue::integer(num::integer(0)));
      for (int64_t i = 0; i < *n; ++i) {
        std::optional<RealParts> next = realMul(p, r, *a, loc);
        if (!next)
          return false;
        r = *next;
      }
      return result(r);
    }
    // Two to a dynamic power has a dynamic exponent.
    if (!operands[0].isStatic() || !isPowerOfTwo(*a) || !a->sign.isStatic() ||
        a->sign.value.getBool() || !a->exponent.isStatic()) {
      fail(loc, "a dynamic power of a real that is not a static power of two");
      return false;
    }
    const APInt &base = a->exponent.value.getInt();
    RealParts r = *a;
    if (num::compare(base, num::integer(1)) == 0)
      r.exponent = k;
    else if (num::compare(base, num::integer(-1)) == 0)
      r.exponent =
          addInts(p, PValue::of(RuntimeValue::integer(num::integer(0))), k,
                  /*subtract=*/true, loc);
    else {
      fail(loc, "a dynamic power of a real other than 2.0 or 0.5");
      return false;
    }
    return result(r);
  }
  if (auto cmp = dyn_cast<ap::RealCmpOp>(op)) {
    std::optional<RealParts> a = parts(0), b = parts(1);
    if (!a || !b)
      return false;
    set(p, op.getResult(0), realCompare(p, cmp.getPredicate(), *a, *b, loc));
    return !failed;
  }
  if (isa<ap::RealFloorOp, ap::RealCeilOp, ap::RealTruncOp>(op)) {
    std::optional<RealParts> a = parts(0);
    if (!a)
      return false;
    APInt::Rounding rounding = isa<ap::RealFloorOp>(op) ? APInt::Rounding::DOWN
                               : isa<ap::RealCeilOp>(op)
                                   ? APInt::Rounding::UP
                                   : APInt::Rounding::TOWARD_ZERO;
    PValue rounded = realRound(p, *a, rounding, loc);
    if (splitRequest)
      return false;
    set(p, op.getResult(0), rounded);
    return !failed;
  }
  if (isa<ap::RealILog2Op>(op)) {
    std::optional<RealParts> a = parts(0);
    if (!a)
      return false;
    // A real rounded to odd lies in the binade of the exact real when its
    // magnitude has its highest bit set and at least two bits.
    if (a->precision && (!a->normalized ||
                         a->magnitude.getType().getIntOrFloatBitWidth() < 2)) {
      fail(loc, "a logarithm of a real rounded to odd whose magnitude is not "
                "normalized");
      return false;
    }
    PValue highest = highestBit(p, *a, loc);
    PValue k = addInts(p, highest, a->exponent, false, loc);
    set(p, op.getResult(0), k);
    return !failed;
  }
  return fail(loc, "unsupported operation on dynamic reals: " +
                       op.getName().getStringRef());
}

/// Returns the layout that holds every one of a set of reals in residual
/// values.
RealLayout Specializer::realLayout(ArrayRef<std::optional<RealParts>> parts) {
  RealLayout layout;
  bool allStatic = true;
  std::optional<APInt> low;
  std::optional<Interval> range;
  for (const std::optional<RealParts> &r : parts) {
    if (!r)
      continue;
    if (r->precision)
      layout.precision = std::max(layout.precision, r->precision);
    if (isZero(*r))
      continue;
    allStatic &= r->exponent.isStatic();
    Interval e = *rangeOf(r->exponent);
    low = low ? minOf(*low, e.lo) : e.lo;
    range = range ? hull(*range, e) : e;
  }
  if (!range)
    range = point(num::integer(0));
  // Static exponents of exact reals align the magnitudes to the lowest.
  if (allStatic && !layout.precision && low) {
    APInt width = num::integer(1);
    for (const std::optional<RealParts> &r : parts) {
      if (!r || isZero(*r))
        continue;
      APInt w = num::add(
          num::sub(r->exponent.value.getInt(), *low),
          num::integer(r->magnitude.getType().getIntOrFloatBitWidth()));
      width = num::max(width, w);
    }
    if (num::compare(width, num::integer(kMaxRealWidth)) <= 0) {
      layout.width = width.getZExtValue();
      layout.exponent = *low;
      layout.range = point(*low);
      return layout;
    }
  }
  layout.width = 1;
  for (const std::optional<RealParts> &r : parts)
    if (r)
      layout.width = std::max(layout.width,
                              r->magnitude.getType().getIntOrFloatBitWidth());
  // The merge is normalized when every real is zero or normalized at the
  // width of the layout.
  layout.normalized = true;
  for (const std::optional<RealParts> &r : parts)
    if (r && !isZero(*r) &&
        (!r->normalized ||
         r->magnitude.getType().getIntOrFloatBitWidth() != layout.width))
      layout.normalized = false;
  layout.range = *range;
  return layout;
}

/// Returns the sign, magnitude, and exponent of a real in a layout, with a
/// null exponent when the layout has a static one.
std::tuple<Value, Value, Value>
Specializer::realAt(Path &p, const std::optional<RealParts> &r,
                    const RealLayout &layout, Location loc) {
  unsigned ew = widthOf(layout.range);
  if (!r || isZero(*r)) {
    Value sign = r ? boolAt(p, r->sign, loc) : constant(p, APInt(1, 0), loc);
    Value exponent = layout.exponent
                         ? Value()
                         : constant(p, layout.range.lo.sextOrTrunc(ew), loc);
    return {sign, constant(p, APInt(layout.width, 0), loc), exponent};
  }
  Value sign = boolAt(p, r->sign, loc);
  Value magnitude = zextTo(p, r->magnitude, layout.width, loc);
  if (layout.exponent) {
    APInt shift = num::sub(r->exponent.value.getInt(), *layout.exponent);
    if (!shift.isZero()) {
      OpBuilder b = at(p);
      magnitude = comb::ShlOp::create(
          b, loc, magnitude, constant(p, shift.zextOrTrunc(layout.width), loc));
    }
    return {sign, magnitude, Value()};
  }
  return {sign, magnitude, intAt(p, r->exponent, ew, loc)};
}

/// Returns the parts of a real held in residual values of a layout.
RealParts Specializer::realOfLayout(Value sign, Value magnitude, Value exponent,
                                    const RealLayout &layout) {
  RealParts r;
  r.sign = PValue::dynamic(Dyn{sign, {}, {}});
  r.magnitude = magnitude;
  r.exponent = layout.exponent
                   ? PValue::of(RuntimeValue::integer(*layout.exponent))
                   : intValue(exponent, layout.range);
  r.precision = layout.precision;
  r.normalized = layout.normalized;
  return r;
}

/// Merges reals at a join block.
std::optional<PValue>
Specializer::mergeReals(ArrayRef<Path *> paths, ArrayRef<PValue> vals,
                        Block *join, std::vector<SmallVector<Value>> &incoming,
                        Location loc) {
  std::vector<std::optional<RealParts>> parts;
  for (auto [q, v] : llvm::zip(paths, vals)) {
    if (v.isUnspecified()) {
      parts.push_back(std::nullopt);
      continue;
    }
    std::optional<RealParts> r = realParts(*q, v, loc);
    if (!r)
      return std::nullopt;
    parts.push_back(*r);
  }
  RealLayout layout = realLayout(parts);
  SmallVector<std::tuple<Value, Value, Value>> values;
  for (auto [q, r] : llvm::zip(paths, parts))
    values.push_back(realAt(*q, r, layout, loc));
  unsigned ew = widthOf(layout.range);
  std::optional<bool> negative = commonSign(parts);
  BlockArgument sign;
  if (!negative)
    sign = join->addArgument(OpBuilder(join->getParent()).getI1Type(), loc);
  BlockArgument magnitude = join->addArgument(
      OpBuilder(join->getParent()).getIntegerType(layout.width), loc);
  BlockArgument exponent;
  if (!layout.exponent)
    exponent =
        join->addArgument(OpBuilder(join->getParent()).getIntegerType(ew), loc);
  for (auto [i, v] : llvm::enumerate(values)) {
    if (!negative)
      incoming[i].push_back(std::get<0>(v));
    incoming[i].push_back(std::get<1>(v));
    if (!layout.exponent)
      incoming[i].push_back(std::get<2>(v));
  }
  RealParts merged = realOfLayout(sign, magnitude, exponent, layout);
  if (negative)
    merged.sign = PValue::of(RuntimeValue::boolean(*negative));
  return realValue(merged);
}

/// Returns the sign of a set of reals when all of them have the same static
/// sign.
std::optional<bool>
Specializer::commonSign(ArrayRef<std::optional<RealParts>> parts) {
  std::optional<bool> sign;
  for (const std::optional<RealParts> &r : parts) {
    if (!r)
      continue;
    if (!r->sign.isStatic() || (sign && *sign != r->sign.value.getBool()))
      return std::nullopt;
    sign = r->sign.value.getBool();
  }
  return sign;
}

/// Selects between two reals.
PValue Specializer::selectReal(Path &p, Value condition, const PValue &t,
                               const PValue &f, Location loc) {
  std::optional<RealParts> a = realParts(p, t, loc), b = realParts(p, f, loc);
  if (!a || !b)
    return PValue::of(RuntimeValue());
  std::vector<std::optional<RealParts>> parts{a, b};
  RealLayout layout = realLayout(parts);
  auto [sa, ma, ea] = realAt(p, a, layout, loc);
  auto [sb, mb, eb] = realAt(p, b, layout, loc);
  OpBuilder bld = at(p);
  std::optional<bool> negative = commonSign(parts);
  Value sign =
      negative ? Value() : arith::SelectOp::create(bld, loc, condition, sa, sb);
  Value magnitude = arith::SelectOp::create(bld, loc, condition, ma, mb);
  Value exponent =
      layout.exponent
          ? Value()
          : arith::SelectOp::create(bld, loc, condition, ea, eb).getResult();
  RealParts selected = realOfLayout(sign, magnitude, exponent, layout);
  if (negative)
    selected.sign = PValue::of(RuntimeValue::boolean(*negative));
  return realValue(selected);
}

/// Returns whether two reals can share a layout without making its
/// magnitudes too wide.
bool Specializer::realsCompatible(const PValue &a, const PValue &b) {
  struct Shape {
    bool zero = false;
    APInt low, high;
  };
  auto shape = [&](const PValue &v) -> std::optional<Shape> {
    Shape s;
    if (v.kind == PValue::Kind::Real) {
      const RealParts &r = *v.real;
      if (isZero(r)) {
        s.zero = true;
        return s;
      }
      Interval e = *rangeOf(r.exponent);
      s.low = e.lo;
      s.high = num::add(
          e.hi, num::integer(r.magnitude.getType().getIntOrFloatBitWidth()));
      return s;
    }
    if (!v.isStatic() || v.value.getKind() != RuntimeValue::Kind::Real)
      return std::nullopt;
    // The positions of the bits of a static real follow from bit counts,
    // without copying a magnitude that may have a million bits.
    const num::Rational &r = v.value.getReal();
    if (r.denominator.isNegative() || !r.denominator.isPowerOf2())
      return std::nullopt;
    if (r.numerator.isZero()) {
      s.zero = true;
      return s;
    }
    int64_t scale = r.denominator.logBase2();
    // The magnitude of a negative numerator has one bit fewer than its
    // two's complement unless it is a power of two.
    const APInt &n = r.numerator;
    unsigned active = !n.isNegative()         ? n.getActiveBits()
                      : n.isNegatedPowerOf2() ? n.getSignificantBits()
                                              : n.getSignificantBits() - 1;
    s.low = num::integer(int64_t(r.numerator.countr_zero()) - scale);
    s.high = num::integer(int64_t(active) - scale);
    return s;
  };
  std::optional<Shape> x = shape(a), y = shape(b);
  if (!x || !y)
    return false;
  // A real with a bit beyond the widest magnitude in either direction merges
  // with no other real, so that its path keeps it static.
  auto bounded = [](const Shape &s) {
    return s.zero ||
           (num::compare(s.low, num::integer(-int64_t(kMaxRealWidth))) >= 0 &&
            num::compare(s.high, num::integer(kMaxRealWidth)) <= 0);
  };
  if (!bounded(*x) || !bounded(*y))
    return false;
  if (x->zero || y->zero)
    return true;
  APInt spread = num::sub(num::max(x->high, y->high), minOf(x->low, y->low));
  return num::compare(spread, num::integer(kMaxRealWidth)) <= 0;
}
