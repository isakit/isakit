//===- Check.cpp - Differential testing of specializations ----------------===//
//
// Each trial draws values for the arguments of a residual function and runs
// it in interpreter mode. It then runs the dynamic IR of the root from the
// initial globals with the pinned values and the drawn inputs stored in them,
// with the encoding assembled from the drawn bits, and compares the outcome,
// the payload of an exception, and every output. A write to a global that is
// not an output is a difference too. The results of cuts are drawn in the
// residual run and replayed in the dynamic run for the same arguments.
//
//===----------------------------------------------------------------------===//

#include "Configured.h"
#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/AP/Arith.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"
#include "isakit/Specialize/PartialEvaluator.h"

#include "circt/Dialect/HW/HWOps.h"
#include "llvm/ADT/Hashing.h"

#include <random>

using namespace mlir;
using namespace isakit::spec;
namespace ap = isakit::ap;
namespace num = isakit::ap::num;
namespace var = isakit::var;
namespace ISA = isakit::isa;
namespace hw = circt::hw;
using llvm::APInt;

/// Returns the bits of a residual value.
static APInt residualBits(const RuntimeValue &v) {
  if (v.getKind() == RuntimeValue::Kind::Bool)
    return APInt(1, v.getBool());
  if (v.getKind() == RuntimeValue::Kind::Label)
    return APInt(32, v.getLabel());
  return v.getBits();
}

/// Converts a residual value to the value of the dynamic IR it stands for.
static RuntimeValue toDynamic(const RuntimeValue &residual, Type type) {
  if (auto array = llvm::dyn_cast<ISA::ArrayType>(type)) {
    if (residual.getKind() != RuntimeValue::Kind::Aggregate)
      return RuntimeValue();
    Elements elements;
    for (const RuntimeValue &v : residual.getElements())
      elements.push_back(toDynamic(v, array.getElementType()));
    return RuntimeValue::aggregate(std::move(elements));
  }
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    if (residual.getKind() != RuntimeValue::Kind::Aggregate)
      return RuntimeValue();
    Elements fields;
    for (auto [v, field] :
         llvm::zip(residual.getElements(), structType.getElements()))
      fields.push_back(toDynamic(v, field.type));
    return RuntimeValue::aggregate(std::move(fields));
  }
  if (residual.isUnspecified() ||
      residual.getKind() == RuntimeValue::Kind::Label)
    return residual;
  APInt bits = residualBits(residual);
  if (llvm::isa<ap::BitsType>(type))
    return RuntimeValue::bits(bits);
  if (llvm::isa<ap::IntType>(type))
    return RuntimeValue::integer(bits);
  if (type.isInteger(1))
    return RuntimeValue::boolean(bits.getBoolValue());
  if (llvm::isa<ISA::EnumType>(type))
    return RuntimeValue::label(bits.getZExtValue());
  return RuntimeValue();
}

/// Returns whether a residual value agrees with the value of the dynamic IR.
/// An unspecified value on either side, at any depth, agrees with any value,
/// as the payload of an inactive constructor of a union does.
static bool matches(const RuntimeValue &residual, const RuntimeValue &dynamic,
                    Type type) {
  if (residual.isUnspecified() || dynamic.isUnspecified())
    return true;
  bool aggregates =
      residual.getKind() == RuntimeValue::Kind::Aggregate &&
      dynamic.getKind() == RuntimeValue::Kind::Aggregate &&
      residual.getElements().size() == dynamic.getElements().size();
  if (auto array = llvm::dyn_cast<ISA::ArrayType>(type); array && aggregates)
    return llvm::all_of(
        llvm::zip(residual.getElements(), dynamic.getElements()),
        [&](auto pair) {
          return matches(std::get<0>(pair), std::get<1>(pair),
                         array.getElementType());
        });
  if (auto structType = llvm::dyn_cast<hw::StructType>(type);
      structType && aggregates &&
      structType.getElements().size() == residual.getElements().size())
    return llvm::all_of(llvm::zip(residual.getElements(), dynamic.getElements(),
                                  structType.getElements()),
                        [&](auto triple) {
                          return matches(std::get<0>(triple),
                                         std::get<1>(triple),
                                         std::get<2>(triple).type);
                        });
  return equal(toDynamic(residual, type), dynamic);
}

static std::string describe(const RuntimeValue &v) {
  std::string text;
  llvm::raw_string_ostream os(text);
  switch (v.getKind()) {
  case RuntimeValue::Kind::Int:
    v.getInt().print(os, /*isSigned=*/true);
    break;
  case RuntimeValue::Kind::Bits:
    printValue(os, v, Type());
    break;
  case RuntimeValue::Kind::Bool:
    os << (v.getBool() ? "TRUE" : "FALSE");
    break;
  case RuntimeValue::Kind::Label:
    os << "label " << v.getLabel();
    break;
  case RuntimeValue::Kind::Aggregate: {
    os << "{";
    llvm::interleaveComma(v.getElements(), os,
                          [&](const RuntimeValue &e) { os << describe(e); });
    os << "}";
    break;
  }
  default:
    os << "?";
    break;
  }
  return text;
}

/// Returns a copy of a value with the element at a path replaced.
static RuntimeValue withLeaf(const RuntimeValue &base, ArrayRef<unsigned> path,
                             const RuntimeValue &leaf) {
  if (path.empty())
    return leaf;
  if (base.getKind() != RuntimeValue::Kind::Aggregate ||
      path.front() >= base.getElements().size())
    return base;
  RuntimeValue copy = base;
  Elements &elements = copy.getMutableElements();
  elements[path.front()] =
      withLeaf(elements[path.front()], path.drop_front(), leaf);
  return copy;
}

static RuntimeValue leafOf(const RuntimeValue &base, ArrayRef<unsigned> path) {
  RuntimeValue v = base;
  for (unsigned index : path) {
    if (v.getKind() != RuntimeValue::Kind::Aggregate ||
        index >= v.getElements().size())
      return RuntimeValue();
    v = v.getElements()[index];
  }
  return v;
}

/// Returns the number of scalars of a type.
static size_t countScalars(Type type) {
  auto structType = llvm::dyn_cast<hw::StructType>(type);
  if (!structType)
    return 1;
  size_t count = 0;
  for (auto field : structType.getElements())
    count += countScalars(field.type);
  return count;
}

/// Returns the operation that a value is a result or a field of a result of,
/// and the position of its first scalar among those of the results, or null
/// for another value.
static std::pair<Operation *, size_t> resultScalar(Value v) {
  size_t scalar = 0;
  while (auto extract = v.getDefiningOp<hw::StructExtractOp>()) {
    v = extract.getInput();
    auto structType = llvm::cast<hw::StructType>(v.getType());
    for (auto field :
         structType.getElements().take_front(extract.getFieldIndex()))
      scalar += countScalars(field.type);
  }
  auto result = llvm::dyn_cast<OpResult>(v);
  if (!result)
    return {nullptr, 0};
  for (Value r :
       result.getOwner()->getResults().take_front(result.getResultNumber()))
    scalar += countScalars(r.getType());
  return {result.getOwner(), scalar};
}

namespace {

struct CutRecord {
  std::string callee;
  bool setter = false;
  SmallVector<int64_t> parameters;
  SmallVector<RuntimeValue> args;
  SmallVector<RuntimeValue> results;
  /// The operation of the static IR, or null for a call.
  ISA::CutOp cut;
};

class Checker {
public:
  Checker(ModuleOp dynamic, ModuleOp residual, const Config &config,
          uint64_t seed, llvm::raw_ostream &err)
      : dynamic(dynamic), residual(residual), config(config), err(err),
        random(seed), reference(dynamic, options, llvm::nulls(), llvm::nulls()),
        specialized(residual, options, llvm::nulls(), err) {}

  LogicalResult run(unsigned trials);

private:
  ModuleOp dynamic, residual;
  const Config &config;
  llvm::raw_ostream &err;
  std::mt19937_64 random;
  EvaluatorOptions options;
  Machine reference, specialized;
  DenseMap<StringAttr, RuntimeValue> initial;
  std::vector<std::pair<StatePath, RuntimeValue>> pinned;
  std::vector<std::pair<StatePath, BitPattern>> partialPinned;
  std::vector<std::pair<StatePath, SmallVector<unsigned>>> labelPinned;
  unsigned differences = 0;

  bool checkRoot(const Root &root, unsigned trial);
  RuntimeValue draw(Type type, ArrayAttr range, ArrayAttr labels, bool state);
  APInt specialFloat(unsigned width);
  bool checkRange(const Root &root, unsigned trial,
                  ArrayRef<RuntimeValue> args, func::FuncOp fn,
                  func::FuncOp source, unsigned index, ArgumentShape &shape,
                  ArrayRef<unsigned> path);
  void report(const Root &root, unsigned trial, ArrayRef<RuntimeValue> args,
              func::FuncOp fn, const Twine &message);
};

} // namespace

/// Draws a random input of a type within a range, or among the labels of an
/// enumeration that are allowed. An input of the state may hold
/// floating-point values.
RuntimeValue Checker::draw(Type type, ArrayAttr range, ArrayAttr labels,
                           bool state) {
  if (auto enumType = llvm::dyn_cast<ISA::EnumType>(type)) {
    if (labels && !labels.empty()) {
      auto name = llvm::cast<StringAttr>(labels[random() % labels.size()]);
      return RuntimeValue::label(*enumType.getLabelIndex(name.getValue()));
    }
    return RuntimeValue::label(random() % enumType.getLabels().size());
  }
  if (auto array = llvm::dyn_cast<hw::ArrayType>(type)) {
    Elements elements;
    for (size_t i = 0; i < array.getNumElements(); ++i)
      elements.push_back(
          draw(array.getElementType(), ArrayAttr(), ArrayAttr(), state));
    return RuntimeValue::aggregate(std::move(elements));
  }
  unsigned width = type.getIntOrFloatBitWidth();
  APInt value(width, 0);
  if (range) {
    APInt lo = llvm::cast<ap::IntAttr>(range[0]).getValue();
    APInt hi = llvm::cast<ap::IntAttr>(range[1]).getValue();
    value = num::drawBetween(lo, hi, [&] { return random(); })
                .sextOrTrunc(width);
  } else if (state && width % 16 == 0 && random() % 2) {
    // Half the bitvectors that may hold floating-point values hold lanes of
    // values that random bits rarely produce.
    unsigned lane = 16u << (random() % 3);
    if (width % lane)
      lane = 16;
    for (unsigned low = 0; low < width; low += lane)
      value.insertBits(specialFloat(lane), low);
  } else {
    for (unsigned i = 0; i < width; ++i)
      if (random() & 1)
        value.setBit(i);
  }
  if (width == 1)
    return RuntimeValue::boolean(value.getBoolValue());
  return RuntimeValue::bits(value);
}

/// Returns a floating-point value of a width of 16, 32, or 64 bits: a zero,
/// a denormal, the smallest or largest normal, one, an infinity, a NaN with
/// a random payload, or a random value with a small exponent, with a random
/// sign.
APInt Checker::specialFloat(unsigned width) {
  unsigned fraction = width == 16 ? 10 : width == 32 ? 23 : 52;
  unsigned exponentBits = width - fraction - 1;
  APInt bits(width, 0);
  auto set = [&](uint64_t exponent, const APInt &f) {
    bits = APInt(width, 0);
    bits.insertBits(f.zextOrTrunc(fraction), 0);
    bits.insertBits(APInt(exponentBits, exponent), fraction);
  };
  APInt randomFraction(fraction, 0);
  for (unsigned i = 0; i < fraction; ++i)
    if (random() & 1)
      randomFraction.setBit(i);
  uint64_t maxExponent = (uint64_t(1) << exponentBits) - 1;
  uint64_t bias = maxExponent >> 1;
  switch (random() % 10) {
  case 0:
    set(0, APInt(fraction, 0));
    break;
  case 1:
    set(0, random() % 2 ? APInt(fraction, 1) : randomFraction);
    break;
  case 2:
    set(0, APInt::getAllOnes(fraction));
    break;
  case 3:
    set(1, random() % 2 ? APInt(fraction, 0) : randomFraction);
    break;
  case 4:
    set(maxExponent - 1,
        random() % 2 ? APInt::getAllOnes(fraction) : randomFraction);
    break;
  case 5:
    set(bias, random() % 2 ? APInt(fraction, 0) : randomFraction);
    break;
  case 6:
    set(maxExponent, APInt(fraction, 0));
    break;
  case 7: {
    // A quiet or signaling NaN, whose payload is not zero.
    APInt f = randomFraction;
    f.setBitVal(fraction - 1, random() % 2);
    if (f.extractBits(fraction - 1, 0).isZero())
      f.setBit(0);
    set(maxExponent, f);
    break;
  }
  default:
    set(bias - 3 + random() % 7, randomFraction);
    break;
  }
  if (random() % 2)
    bits.setBit(width - 1);
  return bits;
}

void Checker::report(const Root &root, unsigned trial,
                     ArrayRef<RuntimeValue> args, func::FuncOp fn,
                     const Twine &message) {
  ++differences;
  if (differences > 10)
    return;
  err << "check " << root.name << " trial " << trial << ": " << message << "\n";
  for (auto [i, arg] : llvm::enumerate(args))
    err << "  " << fn.getArgAttrOfType<StringAttr>(i, "isa.input").getValue()
        << " = " << describe(arg) << "\n";
}

/// Returns whether the instruction that the encoding inputs and the fixed
/// bits of the encoding of a root make matches an exclusion of the root.
static bool excludedInstruction(const Root &root, func::FuncOp fn,
                                ArrayRef<RuntimeValue> args) {
  if (root.exclude.empty())
    return false;
  unsigned window = root.encoding.size();
  std::string bits = root.encoding;
  for (auto [i, arg] : llvm::enumerate(args)) {
    StringRef name = fn.getArgAttrOfType<StringAttr>(i, "isa.input").getValue();
    if (!name.consume_front("encoding["))
      continue;
    unsigned low = 0;
    name.drop_back().split(':').second.getAsInteger(10, low);
    APInt value = arg.getKind() == RuntimeValue::Kind::Bool
                      ? APInt(1, arg.getBool())
                      : arg.getBits();
    for (unsigned b = 0; b < value.getBitWidth(); ++b)
      bits[window - 1 - (low + b)] = value[b] ? '1' : '0';
  }
  return llvm::any_of(root.exclude, [&](const std::string &e) {
    for (unsigned k = 0; k < window; ++k)
      if (e[k] != 'x' && bits[k] != 'x' && e[k] != bits[k])
        return false;
    return true;
  });
}

/// Checks that the input for an integer of an argument has the range that its
/// type and the configuration give it, and sets the integer of a range of one
/// value, which has no input.
bool Checker::checkRange(const Root &root, unsigned trial,
                         ArrayRef<RuntimeValue> args, func::FuncOp fn,
                         func::FuncOp source, unsigned index,
                         ArgumentShape &shape, ArrayRef<unsigned> path) {
  const std::string *text = nullptr;
  for (auto &[name, value] : root.arguments)
    if (std::optional<ArgumentPath> where = resolveArgument(source, name);
        where && where->index == index && ArrayRef(where->path) == path)
      text = &value;
  auto range = argumentRange(shape, path, text);
  if (!range) {
    report(root, trial, args, fn, llvm::toString(range.takeError()));
    return false;
  }
  if (*range && num::compare((*range)->first, (*range)->second) == 0)
    shape.value = withLeaf(shape.value, path,
                           RuntimeValue::integer((*range)->first));
  std::string input =
      "argument:" +
      formatArgument(source, {index, SmallVector<unsigned>(path), Type()});
  for (unsigned i = 0; i < fn.getNumArguments(); ++i) {
    if (fn.getArgAttrOfType<StringAttr>(i, "isa.input") != input)
      continue;
    auto actual = fn.getArgAttrOfType<ArrayAttr>(i, "isa.range");
    auto bound = [&](unsigned k) {
      return llvm::cast<ap::IntAttr>(actual[k]).getValue();
    };
    if (!*range || !actual ||
        num::compare(bound(0), (*range)->first) != 0 ||
        num::compare(bound(1), (*range)->second) != 0) {
      report(root, trial, args, fn, "the input " + input + " has a wrong range");
      return false;
    }
  }
  return true;
}

bool Checker::checkRoot(const Root &root, unsigned trial) {
  auto fn = residual.lookupSymbol<func::FuncOp>(root.name);
  auto source = lookupFunction(dynamic, root.function);
  if (!fn || !source) {
    err << "check " << root.name << ": the root is missing\n";
    return false;
  }

  // Draw the inputs, again while the instruction matches an exclusion of the
  // root, outside of which the specialization holds. A trial whose draws all
  // match an exclusion checks nothing.
  SmallVector<RuntimeValue> args;
  bool drawn = false;
  for (unsigned attempt = 0; attempt < 100 && !drawn; ++attempt) {
    args.clear();
    for (unsigned i = 0; i < fn.getNumArguments(); ++i) {
      auto input = fn.getArgAttrOfType<StringAttr>(i, "isa.input");
      bool state = input && input.getValue().starts_with("global:");
      args.push_back(draw(fn.getArgumentTypes()[i],
                          fn.getArgAttrOfType<ArrayAttr>(i, "isa.range"),
                          fn.getArgAttrOfType<ArrayAttr>(i, "isa.labels"),
                          state));
    }
    drawn = !excludedInstruction(root, fn, args);
  }
  if (!drawn)
    return true;

  // Run the specialization, drawing the results of cuts.
  std::vector<CutRecord> cuts;
  specialized.setCallHook([&](StringRef callee, ArrayRef<RuntimeValue> values,
                              Operation *op)
                              -> std::optional<SmallVector<RuntimeValue>> {
    CutRecord record{callee.str(), false, {}, SmallVector<RuntimeValue>(values),
                     {},           {}};
    if (auto cut = dyn_cast<ISA::CutOp>(op)) {
      record.cut = cut;
      record.setter = cut.getSetter();
      if (std::optional<ArrayRef<int64_t>> parameters = cut.getParameters())
        record.parameters.append(parameters->begin(), parameters->end());
    }
    llvm::hash_code hash = llvm::hash_value(callee);
    for (const RuntimeValue &v : values)
      if (!v.isUnspecified() && v.getKind() != RuntimeValue::Kind::Aggregate)
        hash = llvm::hash_combine(hash, llvm::hash_value(residualBits(v)));
    std::mt19937_64 generator(hash);
    // The ranges that the integer scalars of the results must lie in.
    ArrayAttr ranges = op->getAttrOfType<ArrayAttr>("isa.ranges");
    size_t scalar = 0;
    std::function<RuntimeValue(Type)> generate = [&](Type t) -> RuntimeValue {
      if (auto structType = llvm::dyn_cast<hw::StructType>(t)) {
        Elements fields;
        for (auto field : structType.getElements())
          fields.push_back(generate(field.type));
        return RuntimeValue::aggregate(std::move(fields));
      }
      ArrayAttr range;
      if (ranges && scalar < ranges.size())
        range = llvm::dyn_cast<ArrayAttr>(ranges[scalar]);
      ++scalar;
      if (auto enumType = llvm::dyn_cast<ISA::EnumType>(t))
        return RuntimeValue::label(generator() % enumType.getLabels().size());
      unsigned width = t.getIntOrFloatBitWidth();
      APInt v(width, 0);
      if (range) {
        APInt lo = llvm::cast<ap::IntAttr>(range[0]).getValue();
        APInt hi = llvm::cast<ap::IntAttr>(range[1]).getValue();
        // An offset below the size of the range, from 64 more random bits
        // than the size has.
        APInt span = num::add(num::sub(hi, lo), num::integer(1));
        unsigned bits = span.getActiveBits() + 64;
        APInt draw(bits, 0);
        for (unsigned low = 0; low < bits; low += 64)
          draw.insertBits(
              APInt(64, generator()).trunc(std::min(64u, bits - low)), low);
        APInt offset = draw.urem(span.zextOrTrunc(bits));
        v = num::add(lo, num::normalize(offset.zext(bits + 1)))
                .sextOrTrunc(width);
      } else {
        for (unsigned b = 0; b < width; ++b)
          if (generator() & 1)
            v.setBit(b);
      }
      return width == 1 ? RuntimeValue::boolean(v[0]) : RuntimeValue::bits(v);
    };
    for (Type t : op->getResultTypes())
      record.results.push_back(generate(t));
    cuts.push_back(record);
    return record.results;
  });
  CallResult actual = specialized.call(fn, args);
  if (actual.outcome != Outcome::Exit || actual.results.empty()) {
    report(root, trial, args, fn, "the specialization did not return");
    return false;
  }
  auto outcomeType = llvm::cast<ISA::EnumType>(fn.getResultTypes().front());
  std::string actualOutcome =
      llvm::cast<StringAttr>(
          outcomeType.getLabels()[actual.results.front().getLabel()])
          .str();

  // Prepare the dynamic run. The arguments of a root that takes them start
  // from the shapes the frontend gives them, with the values the
  // configuration gives some of their leaves.
  SmallVector<RuntimeValue> rootArgs;
  bool typed = root.encoding.empty() && source.getNumArguments() > 0 &&
               !takesUnit(source);
  if (typed) {
    llvm::Expected<SmallVector<ArgumentShape>> shapes =
        argumentShapes(root, source, reference);
    if (!shapes) {
      report(root, trial, args, fn, llvm::toString(shapes.takeError()));
      return false;
    }
    for (auto [i, shape] : llvm::enumerate(*shapes)) {
      for (const IntegerBounds &integer : shape.integers)
        if (!checkRange(root, trial, args, fn, source, i, shape, integer.path))
          return false;
      rootArgs.push_back(std::move(shape.value));
    }
    for (auto &[path, text] : root.arguments) {
      std::optional<ArgumentPath> where = resolveArgument(source, path);
      if (!where)
        continue;
      RuntimeValue &arg = rootArgs[where->index];
      RuntimeValue leaf = leafOf(arg, where->path);
      if (std::optional<RuntimeValue> value =
              parseValue(text, where->type, &leaf))
        arg = withLeaf(arg, where->path, *value);
    }
  }
  for (auto &[name, value] : initial)
    reference.getGlobal(name)->value = value;
  unsigned window = root.encoding.empty() ? 32 : root.encoding.size();
  APInt instruction(window, 0);
  llvm::StringMap<RuntimeValue> choices;
  for (auto [i, arg] : llvm::enumerate(args)) {
    StringRef name = fn.getArgAttrOfType<StringAttr>(i, "isa.input").getValue();
    if (name.consume_front("encoding[")) {
      auto [high, low] = name.drop_back().split(':');
      unsigned lo = 0;
      low.getAsInteger(10, lo);
      instruction.insertBits(residualBits(arg), lo);
    } else if (name.consume_front("impdef:")) {
      choices[name] = arg;
    } else if (name.consume_front("global:")) {
      std::optional<StatePath> where = resolvePath(dynamic, name);
      if (!where) {
        err << "check " << root.name << ": unknown input " << name << "\n";
        return false;
      }
      Cell *cell = reference.getGlobal(where->global);
      cell->value =
          withLeaf(cell->value, where->path, toDynamic(arg, where->type));
    } else if (name.consume_front("argument:")) {
      std::optional<ArgumentPath> where = resolveArgument(source, name);
      if (!where || !typed) {
        err << "check " << root.name << ": unknown input " << name << "\n";
        return false;
      }
      RuntimeValue &value = rootArgs[where->index];
      value = withLeaf(value, where->path, toDynamic(arg, where->type));
    }
  }
  // The bits of an argument that a pattern of the configuration fixes take
  // their pinned values, as the residual function reads them.
  for (auto &[path, text] : root.arguments) {
    std::optional<ArgumentPath> where = resolveArgument(source, path);
    if (!where)
      continue;
    RuntimeValue &value = rootArgs[where->index];
    RuntimeValue leaf = leafOf(value, where->path);
    if (std::optional<BitPattern> pattern =
            parsePattern(text, where->type, &leaf)) {
      if (leaf.getKind() != RuntimeValue::Kind::Bits)
        continue;
      APInt bits = (leaf.getBits() & ~pattern->mask) | pattern->value;
      value = withLeaf(value, where->path, RuntimeValue::bits(bits));
    }
  }
  // An input of a whole array holds its pinned elements too, so the pinned
  // values are stored after the inputs.
  for (auto &[where, value] : pinned) {
    Cell *cell = reference.getGlobal(where.global);
    cell->value = withLeaf(cell->value, where.path, value);
  }
  // The pinned bits of a partially pinned input replace the drawn ones.
  for (auto &[where, pattern] : partialPinned) {
    Cell *cell = reference.getGlobal(where.global);
    RuntimeValue leaf = leafOf(cell->value, where.path);
    APInt bits =
        leaf.getKind() == RuntimeValue::Kind::Bits &&
                leaf.getBits().getBitWidth() == pattern.mask.getBitWidth()
            ? leaf.getBits()
            : APInt(pattern.mask.getBitWidth(), 0);
    bits = (bits & ~pattern.mask) | pattern.value;
    cell->value = withLeaf(cell->value, where.path, RuntimeValue::bits(bits));
  }
  // An input pinned to several labels holds one of them, also when the
  // residual function does not take it as an argument.
  for (auto &[where, labels] : labelPinned) {
    Cell *cell = reference.getGlobal(where.global);
    RuntimeValue leaf = leafOf(cell->value, where.path);
    if (leaf.getKind() != RuntimeValue::Kind::Label ||
        !llvm::is_contained(labels, leaf.getLabel()))
      cell->value = withLeaf(cell->value, where.path,
                             RuntimeValue::label(labels.front()));
  }
  if (!root.encoding.empty())
    for (unsigned bit = 0; bit < window; ++bit)
      if (root.encoding[window - 1 - bit] == '1')
        instruction.setBit(bit);
  DenseMap<StringAttr, RuntimeValue> before;
  for (auto &[name, value] : initial)
    before[name] = reference.getGlobal(name)->value;

  size_t replayed = 0;
  std::string stoppedAt;
  // The first call to a cut that does not match the next cut of the
  // specialization.
  std::string unmatched;
  // The last cut that each call of the dynamic IR replayed, by the depth of its
  // frame, and the first wrong range of the result of a cut.
  DenseMap<std::pair<size_t, Operation *>, size_t> replayedBy;
  std::string wrongRange;
  reference.setFactHook([&](Operation *op, ArrayRef<RuntimeValue> operands) {
    auto fact = cast<ap::IntAssumeOp>(op);
    if (!wrongRange.empty())
      return;
    auto [call, scalar] = resultScalar(fact.getValue());
    auto it = replayedBy.find({reference.depth(), call});
    if (!call || it == replayedBy.end())
      return;
    ISA::CutOp cut = cuts[it->second].cut;
    auto ranges =
        cut ? cut->getAttrOfType<ArrayAttr>("isa.ranges") : ArrayAttr();
    if (!ranges || scalar >= ranges.size())
      return;
    auto range = llvm::dyn_cast<ArrayAttr>(ranges[scalar]);
    if (!range)
      return;
    APInt low = llvm::cast<ap::IntAttr>(range[0]).getValue();
    APInt high = llvm::cast<ap::IntAttr>(range[1]).getValue();
    // A result whose type gives it a range has a fact of its type before an
    // assertion about it, so only the assertion gives this range.
    if (fact.getAsserted()) {
      wrongRange = "the cut " + cuts[it->second].callee +
                   " has a range for a result that only an assertion gives";
      return;
    }
    for (size_t k = 1; k + 1 < operands.size(); k += 2) {
      const APInt &lo = operands[k].getInt(), &hi = operands[k + 1].getInt();
      if (num::compare(lo, hi) <= 0 &&
          (num::compare(lo, low) < 0 || num::compare(high, hi) < 0))
        wrongRange = "the range of a result of the cut " +
                     cuts[it->second].callee + " leaves out values of its type";
    }
  });
  reference.setCallHook(
      [&](StringRef callee, ArrayRef<RuntimeValue> values,
          Operation *op) -> std::optional<SmallVector<RuntimeValue>> {
        auto function = dynamic.lookupSymbol<func::FuncOp>(callee);
        if (!function)
          return std::nullopt;
        SmallVector<const RuntimeValue *> statics;
        for (const RuntimeValue &v : values)
          statics.push_back(&v);
        ConfiguredCall decision = decideCall(config, function, statics);
        switch (decision.kind) {
        case ConfiguredCall::Kind::None:
        case ConfiguredCall::Kind::Invalid:
          return std::nullopt;
        case ConfiguredCall::Kind::Value:
          return SmallVector<RuntimeValue>{decision.value};
        case ConfiguredCall::Kind::Choice: {
          auto it = choices.find(decision.choice);
          if (it == choices.end())
            return std::nullopt;
          return SmallVector<RuntimeValue>{
              toDynamic(it->second, function.getResultTypes().front())};
        }
        case ConfiguredCall::Kind::Cut: {
          // A cut that does not return ends the run with its outcome.
          auto qualifier = function->getAttrOfType<StringAttr>("isa.qualifier");
          if (qualifier && qualifier.getValue() == "noreturn") {
            stoppedAt = baseName(callee).str();
            reference.stop();
          }
          // The parameters of the callee are not operands of the cut, and
          // the cuts of both runs happen in the same order.
          SmallVector<std::pair<RuntimeValue, Type>> operands;
          SmallVector<int64_t> parameters;
          for (auto [i, v] : llvm::enumerate(values)) {
            if (!function.getArgAttr(i, "isa.parameter")) {
              operands.push_back({v, function.getArgumentTypes()[i]});
              continue;
            }
            parameters.push_back(v.getKind() == RuntimeValue::Kind::Int &&
                                         v.getInt().getSignificantBits() <= 64
                                     ? v.getInt().getSExtValue()
                                     : INT64_MIN);
          }
          bool same = replayed < cuts.size();
          if (same) {
            CutRecord &record = cuts[replayed];
            same = baseName(callee) == record.callee &&
                   record.setter == function->hasAttr("isa.setter") &&
                   record.parameters == parameters &&
                   record.args.size() == operands.size();
            for (size_t i = 0; same && i < operands.size(); ++i)
              same = matches(record.args[i], operands[i].first,
                             operands[i].second);
          }
          if (!same) {
            if (unmatched.empty())
              unmatched = baseName(callee).str();
            if (!stoppedAt.empty())
              return SmallVector<RuntimeValue>();
            return std::nullopt;
          }
          SmallVector<RuntimeValue> results;
          for (auto [r, type] :
               llvm::zip(cuts[replayed].results, op->getResultTypes()))
            results.push_back(toDynamic(r, type));
          replayedBy[{reference.depth(), op}] = replayed;
          ++replayed;
          return results;
        }
        }
        return std::nullopt;
      });
  if (!root.encoding.empty())
    rootArgs.push_back(RuntimeValue::bits(instruction));
  else if (takesUnit(source))
    rootArgs.push_back(RuntimeValue::aggregate({}));
  CallResult expected = reference.call(source, rootArgs);
  if (!wrongRange.empty()) {
    report(root, trial, args, fn, wrongRange);
    return false;
  }
  std::string expectedOutcome;
  if (expected.outcome == Outcome::DynamicError)
    expectedOutcome = "Error_" + expected.errorCode;
  else if (expected.outcome == Outcome::Stopped)
    expectedOutcome = "Cut_" + stoppedAt;
  else if (expected.outcome != Outcome::Exit) {
    report(root, trial, args, fn, "the dynamic IR did not run to an outcome");
    return false;
  } else if (expected.exception)
    expectedOutcome =
        "Exception_" + expected.exception->getExceptionType().str();
  else
    expectedOutcome = "Retired";
  for (auto &[where, value] : pinned)
    if (!equal(leafOf(reference.getGlobal(where.global)->value, where.path),
               value))
      expectedOutcome = "Unpinned";
  for (auto &[where, pattern] : partialPinned)
    if (!matchesPattern(
            leafOf(reference.getGlobal(where.global)->value, where.path),
            pattern))
      expectedOutcome = "Unpinned";
  for (auto &[where, labels] : labelPinned) {
    RuntimeValue leaf =
        leafOf(reference.getGlobal(where.global)->value, where.path);
    if (leaf.getKind() != RuntimeValue::Kind::Label ||
        !llvm::is_contained(labels, leaf.getLabel()))
      expectedOutcome = "Unpinned";
  }

  for (const auto &[leafPath, range] : uncheckedRanges(dynamic, reference)) {
    const StatePath &where = leafPath;
    bool isPinned = llvm::any_of(pinned, [&](const auto &pin) {
      return pin.first.global == where.global && pin.first.path == where.path;
    });
    RuntimeValue leaf =
        leafOf(reference.getGlobal(where.global)->value, where.path);
    if (!isPinned && leaf.getKind() == RuntimeValue::Kind::Int &&
        (num::compare(leaf.getInt(), range.first) < 0 ||
         num::compare(leaf.getInt(), range.second) > 0))
      expectedOutcome = "Unpinned";
  }

  bool ok = true;
  if (!unmatched.empty()) {
    report(root, trial, args, fn,
           "the dynamic IR calls the cut " + unmatched +
               " where the specialization does not, or with other operands");
    ok = false;
  } else if (replayed != cuts.size()) {
    report(root, trial, args, fn,
           "the specialization calls the cut " + cuts[replayed].callee +
               ", which the dynamic IR does not");
    ok = false;
  }
  if (actualOutcome != expectedOutcome) {
    report(root, trial, args, fn,
           "outcome " + actualOutcome + ", expected " + expectedOutcome);
    return false;
  }

  // Compare the payload and the outputs.
  SmallVector<StatePath> outputs;
  for (unsigned i = 1; i < fn.getNumResults(); ++i) {
    StringRef name =
        fn.getResultAttrOfType<StringAttr>(i, "isa.output").getValue();
    if (name.consume_front("payload:")) {
      if (expected.exception && expectedOutcome != "Unpinned" &&
          expected.exception->getExceptionType().getValue() == name) {
        auto decl = dynamic.lookupSymbol<ISA::ExceptionTypeOp>(name);
        if (!matches(actual.results[i], expected.exception->getPayload(),
                     decl.getPayload())) {
          report(root, trial, args, fn,
                 "payload " + describe(actual.results[i]) + ", expected " +
                     describe(expected.exception->getPayload()));
          ok = false;
        }
      }
      continue;
    }
    if (name == "result" || name.consume_front("result:")) {
      if (expectedOutcome != "Retired" || expected.results.empty())
        continue;
      Type type = source.getResultTypes().front();
      std::optional<SmallVector<unsigned>> path = resolveFields(
          type, name == "result" ? StringRef() : ("." + name).str());
      if (!path)
        continue;
      RuntimeValue value = leafOf(expected.results.front(), *path);
      if (!matches(actual.results[i], value, type)) {
        report(root, trial, args, fn,
               "output " +
                   fn.getResultAttrOfType<StringAttr>(i, "isa.output")
                       .getValue() +
                   " = " + describe(actual.results[i]) + ", expected " +
                   describe(value));
        ok = false;
      }
      continue;
    }
    if (!name.consume_front("global:"))
      continue;
    std::optional<StatePath> where = resolvePath(dynamic, name);
    if (!where)
      continue;
    outputs.push_back(*where);
    RuntimeValue final =
        leafOf(reference.getGlobal(where->global)->value, where->path);
    if (!matches(actual.results[i], final, where->type)) {
      report(root, trial, args, fn,
             "output " + name + " = " + describe(actual.results[i]) +
                 ", expected " + describe(final));
      ok = false;
    }
  }

  // Every other leaf keeps its value.
  std::function<void(const RuntimeValue &, const RuntimeValue &, StatePath)>
      unchanged = [&](const RuntimeValue &now, const RuntimeValue &then,
                      StatePath where) {
        // A leaf that becomes unspecified, such as the payload of a
        // constructor that is no longer active, needs no output.
        if (equal(now, then) || now.isUnspecified())
          return;
        for (const StatePath &output : outputs)
          if (output.global == where.global &&
              ArrayRef(output.path)
                      .take_front(
                          std::min(output.path.size(), where.path.size())) ==
                  ArrayRef(where.path)
                      .take_front(
                          std::min(output.path.size(), where.path.size())))
            if (output.path.size() <= where.path.size())
              return;
        for (auto &[pin, value] : pinned)
          if (pin.global == where.global && pin.path == where.path)
            return;
        if (now.getKind() == RuntimeValue::Kind::Aggregate &&
            then.getKind() == RuntimeValue::Kind::Aggregate &&
            now.getElements().size() == then.getElements().size()) {
          for (size_t i = 0; i < now.getElements().size(); ++i) {
            StatePath child = where;
            child.path.push_back(i);
            unchanged(now.getElements()[i], then.getElements()[i], child);
          }
          return;
        }
        report(root, trial, args, fn,
               "the dynamic IR writes " + formatPath(dynamic, where) +
                   ", which is not an output");
        ok = false;
      };
  for (auto &[name, value] : before)
    unchanged(reference.getGlobal(name)->value, value, {name, {}, Type()});
  return ok;
}

LogicalResult Checker::run(unsigned trials) {
  // The pinned state holds from the start, as in the partial evaluator.
  SmallVector<std::pair<StatePath, RuntimeValue>> early;
  for (auto &[path, text] : config.pinned)
    if (std::optional<StatePath> where = resolvePath(dynamic, path))
      if (std::optional<RuntimeValue> value = parseValue(text, where->type))
        early.push_back({*where, *value});
  std::string invalid;
  auto settle = [&](StringAttr global, RuntimeValue &value) {
    Type type = dynamic.lookupSymbol<var::GlobalOp>(global).getType();
    for (auto &[where, pin] : early)
      if (where.global == global) {
        if (!fitsLeaf(value, where.path, pin) && invalid.empty())
          invalid = formatPath(dynamic, where);
        value = withPinnedLeaf(value, type, where.path, pin);
      }
  };
  reference.setCallHook([&](StringRef callee, ArrayRef<RuntimeValue> values,
                            Operation *) {
    return configuredValue(config, dynamic.lookupSymbol<func::FuncOp>(callee),
                           values);
  });
  bool initialized = reference.initialize(settle);
  if (!invalid.empty()) {
    err << "check: invalid value for " << invalid << "\n";
    return failure();
  }
  if (!initialized) {
    err << "check: the global initializers failed\n";
    return failure();
  }
  for (auto global : dynamic.getOps<var::GlobalOp>())
    if (Cell *cell = reference.getGlobal(global.getSymNameAttr()))
      initial[global.getSymNameAttr()] = cell->value;
  for (auto &[path, text] : config.pinned) {
    std::optional<StatePath> where = resolvePath(dynamic, path);
    if (!where)
      return failure();
    RuntimeValue like = leafOf(initial[where->global], where->path);
    if (std::optional<BitPattern> pattern =
            parsePattern(text, where->type, &like)) {
      partialPinned.push_back({*where, *pattern});
      continue;
    }
    if (std::optional<SmallVector<unsigned>> labels =
            parseLabels(text, where->type)) {
      labelPinned.push_back({*where, std::move(*labels)});
      continue;
    }
    std::optional<RuntimeValue> value = parseValue(text, where->type, &like);
    if (!value)
      return failure();
    pinned.push_back({*where, *value});
  }
  for (const Root &root : config.roots)
    for (unsigned trial = 0; trial < trials; ++trial)
      checkRoot(root, trial);
  if (differences)
    err << "check: " << differences << " differences\n";
  return success(differences == 0);
}

LogicalResult isakit::spec::checkSpecialization(ModuleOp dynamic,
                                                ModuleOp residual,
                                                const Config &config,
                                                unsigned trials, uint64_t seed,
                                                llvm::raw_ostream &err) {
  return Checker(dynamic, residual, config, seed, err).run(trials);
}
