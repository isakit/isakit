//===- Value.cpp - Runtime values of the evaluator ------------------------===//

#include "isakit/Specialize/Value.h"
#include "isakit/Dialect/ISA/ISA.h"

using namespace isakit;
using namespace isakit::spec;
using llvm::APInt;

RuntimeValue RuntimeValue::poison() {
  RuntimeValue v;
  v.data = PoisonData{};
  return v;
}

RuntimeValue RuntimeValue::integer(APInt value) {
  RuntimeValue v;
  v.data = IntData{ap::num::normalize(value)};
  return v;
}

RuntimeValue RuntimeValue::bits(APInt value) {
  RuntimeValue v;
  v.data = BitsData{std::move(value)};
  return v;
}

RuntimeValue RuntimeValue::real(ap::num::Rational value) {
  RuntimeValue v;
  v.data = RealData{std::move(value)};
  return v;
}

RuntimeValue RuntimeValue::boolean(bool value) {
  RuntimeValue v;
  v.data = BoolData{value};
  return v;
}

RuntimeValue RuntimeValue::string(std::string value) {
  RuntimeValue v;
  v.data = StringData{std::make_shared<const std::string>(std::move(value))};
  return v;
}

RuntimeValue RuntimeValue::label(unsigned index) {
  RuntimeValue v;
  v.data = LabelData{index};
  return v;
}

RuntimeValue RuntimeValue::aggregate(Elements elements) {
  RuntimeValue v;
  v.data = AggregateData{std::make_shared<Elements>(std::move(elements))};
  return v;
}

RuntimeValue RuntimeValue::exception(mlir::StringAttr type,
                                     RuntimeValue payload) {
  RuntimeValue v;
  v.data = ExceptionData{
      type, std::make_shared<const RuntimeValue>(std::move(payload))};
  return v;
}

RuntimeValue RuntimeValue::ref(std::shared_ptr<Cell> cell) {
  RuntimeValue v;
  v.data = RefData{std::move(cell)};
  return v;
}

Elements &RuntimeValue::getMutableElements() {
  std::shared_ptr<Elements> &elements = std::get<AggregateData>(data).elements;
  if (elements.use_count() > 1)
    elements = std::make_shared<Elements>(*elements);
  return *elements;
}

bool spec::equal(const RuntimeValue &a, const RuntimeValue &b) {
  if (a.getKind() != b.getKind())
    return false;
  switch (a.getKind()) {
  case RuntimeValue::Kind::Unspecified:
  case RuntimeValue::Kind::Poison:
    return true;
  case RuntimeValue::Kind::Int:
    return ap::num::compare(a.getInt(), b.getInt()) == 0;
  case RuntimeValue::Kind::Bits:
    return a.getBits().getBitWidth() == b.getBits().getBitWidth() &&
           a.getBits() == b.getBits();
  case RuntimeValue::Kind::Real:
    return ap::num::compare(a.getReal(), b.getReal()) == 0;
  case RuntimeValue::Kind::Bool:
    return a.getBool() == b.getBool();
  case RuntimeValue::Kind::String:
    return a.getString() == b.getString();
  case RuntimeValue::Kind::Label:
    return a.getLabel() == b.getLabel();
  case RuntimeValue::Kind::Aggregate:
    return llvm::equal(a.getElements(), b.getElements(), equal);
  case RuntimeValue::Kind::Exception:
    return a.getExceptionType() == b.getExceptionType() &&
           equal(a.getPayload(), b.getPayload());
  case RuntimeValue::Kind::Ref:
    return &a.getCell() == &b.getCell();
  }
  return false;
}

/// Prints a bitvector in hexadecimal as the herdtools7 bitvector printer
/// does: one digit for a partial top byte of at most four bits, two digits
/// for a larger partial byte, and two digits for every full byte.
static void printBits(llvm::raw_ostream &os, const APInt &bits) {
  unsigned width = bits.getBitWidth();
  unsigned partial = width % 8;
  unsigned digits = (width / 8) * 2 + (partial == 0 ? 0 : partial > 4 ? 2 : 1);
  os << "0x";
  for (unsigned i = digits; i-- > 0;) {
    unsigned lo = i * 4;
    unsigned nibble = 0;
    for (unsigned k = 0; k < 4 && lo + k < width; ++k)
      nibble |= bits[lo + k] << k;
    os << "0123456789abcdef"[nibble];
  }
}

void spec::printValue(llvm::raw_ostream &os, const RuntimeValue &value,
                      mlir::Type type) {
  switch (value.getKind()) {
  case RuntimeValue::Kind::Int:
    value.getInt().print(os, /*isSigned=*/true);
    return;
  case RuntimeValue::Kind::Bits:
    printBits(os, value.getBits());
    return;
  case RuntimeValue::Kind::Real: {
    const ap::num::Rational &r = value.getReal();
    r.numerator.print(os, /*isSigned=*/true);
    if (ap::num::compare(r.denominator, ap::num::integer(1)) != 0) {
      os << "/";
      r.denominator.print(os, /*isSigned=*/true);
    }
    return;
  }
  case RuntimeValue::Kind::Bool:
    os << (value.getBool() ? "TRUE" : "FALSE");
    return;
  case RuntimeValue::Kind::String:
    os << value.getString();
    return;
  case RuntimeValue::Kind::Label: {
    auto enumType = llvm::cast<isa::EnumType>(type);
    os << llvm::cast<mlir::StringAttr>(enumType.getLabels()[value.getLabel()])
              .getValue();
    return;
  }
  default:
    os << "<unprintable>";
    return;
  }
}
