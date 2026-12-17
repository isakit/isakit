//===- Evaluator.cpp - Interpreter mode of the specializer ----------------===//
//
// The evaluator keeps an explicit stack of frames, so the depth of ASL
// recursion does not depend on the host stack. Each operation is evaluated
// by a handler selected by its type. An operation free of memory effects
// whose operands include an unspecified or poison value produces unspecified
// or poison results, and the operations that observe a value report either
// as an internal error.
//
//===----------------------------------------------------------------------===//

#include "isakit/Specialize/Evaluator.h"
#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/AP/Arith.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"
#include "isakit/Specialize/Value.h"

#include "circt/Dialect/HW/HWOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/SymbolTable.h"
#include "mlir/Interfaces/SideEffectInterfaces.h"
#include "llvm/ADT/TypeSwitch.h"

#include <random>

using namespace mlir;
using namespace isakit::spec;
namespace ap = isakit::ap;
namespace num = isakit::ap::num;
namespace var = isakit::var;
namespace ISA = isakit::isa;
using llvm::APInt;

namespace {

struct Frame {
  /// The function or global whose body runs in the frame.
  Operation *owner;
  DenseMap<Value, RuntimeValue> values;
  Block::iterator ip;
  /// The call or invoke of this frame waiting for the frame above it.
  Operation *pending = nullptr;
};

class Evaluator {
public:
  Evaluator(ModuleOp module, const EvaluatorOptions &options,
            llvm::raw_ostream &out, llvm::raw_ostream &err)
      : module(module), options(options), out(out), err(err), symbols(module),
        random(options.seed.value_or(0)) {}

  EvaluationResult run();

private:
  ModuleOp module;
  const EvaluatorOptions &options;
  llvm::raw_ostream &out;
  llvm::raw_ostream &err;
  SymbolTable symbols;
  std::mt19937_64 random;

  std::vector<Frame> stack;
  DenseMap<StringAttr, std::shared_ptr<Cell>> globals;
  /// The number of active frames of each function.
  DenseMap<Operation *, unsigned> active;
  /// The results of the last frame that returned to an empty stack.
  SmallVector<RuntimeValue> returned;
  uint64_t steps = 0;
  EvaluationResult result{Outcome::Exit};

  bool runFrames();
  bool execute(Operation &op);

  const RuntimeValue &get(Value value) { return stack.back().values[value]; }
  bool set(Value value, RuntimeValue v);
  bool setUnspecified(Operation *op, bool poison = false);
  bool checkArraySize(uint64_t length, const RuntimeValue &element,
                      Location loc);
  void enter(Block *block, ArrayRef<RuntimeValue> args);
  SmallVector<RuntimeValue> values(ValueRange range);

  bool call(Operation *op, StringRef callee, ArrayRef<RuntimeValue> args);
  bool checkRecursionLimit(func::FuncOp func, unsigned depth, Location loc);
  bool ret(ArrayRef<RuntimeValue> results);
  bool raise(RuntimeValue exception, Location loc);
  bool branch(Block *dest, ValueRange operands);

  bool checkFact(Operation *op, bool holds);
  std::optional<RuntimeValue> constant(Attribute attr, Type type, Location loc);
  std::optional<RuntimeValue> arbitrary(Type type, ArrayRef<RuntimeValue> shape,
                                        ArrayRef<int64_t> ranges,
                                        size_t &operand, size_t &integer,
                                        Location loc);
  APInt randomBelow(const APInt &bound);

  bool dynamicError(Location loc, StringRef code, const Twine &message);
  bool internalError(Location loc, const Twine &message);
  bool resourceError(Location loc, const Twine &message);
};

} // namespace

//===----------------------------------------------------------------------===//
// Diagnostics
//===----------------------------------------------------------------------===//

/// Prints the first file location within a location.
static void printLocation(llvm::raw_ostream &os, Location loc) {
  loc->walk([&](Location l) {
    if (auto file = dyn_cast<FileLineColLoc>(l)) {
      os << file.getFilename().getValue() << ":" << file.getLine() << ":"
         << file.getColumn() << ": ";
      return WalkResult::interrupt();
    }
    return WalkResult::advance();
  });
}

bool Evaluator::dynamicError(Location loc, StringRef code,
                             const Twine &message) {
  out.flush();
  printLocation(err, loc);
  err << "ASL Dynamic error (DE_" << code << "): " << message << "\n";
  result = {Outcome::DynamicError, 1};
  return false;
}

bool Evaluator::internalError(Location loc, const Twine &message) {
  out.flush();
  printLocation(err, loc);
  err << "internal error: " << message << "\n";
  result = {Outcome::InternalError};
  return false;
}

bool Evaluator::resourceError(Location loc, const Twine &message) {
  out.flush();
  printLocation(err, loc);
  err << "resource limit: " << message << "\n";
  result = {Outcome::ResourceError};
  return false;
}

//===----------------------------------------------------------------------===//
// Frames and control flow
//===----------------------------------------------------------------------===//

bool Evaluator::set(Value value, RuntimeValue v) {
  unsigned bits = 0;
  switch (v.getKind()) {
  case RuntimeValue::Kind::Int:
    bits = v.getInt().getBitWidth();
    break;
  case RuntimeValue::Kind::Bits:
    bits = v.getBits().getBitWidth();
    break;
  case RuntimeValue::Kind::Real:
    bits = num::bitWidth(v.getReal());
    break;
  default:
    break;
  }
  if (bits > options.maxBits)
    return resourceError(value.getLoc(), "a value exceeds the bit limit");
  stack.back().values[value] = std::move(v);
  return true;
}

bool Evaluator::setUnspecified(Operation *op, bool poison) {
  for (Value r : op->getResults())
    stack.back().values[r] = poison ? RuntimeValue::poison() : RuntimeValue();
  return true;
}

/// Returns the number of bits a copy of a value allocates, since integers and
/// bitvectors wider than a machine word own their storage while aggregates
/// share theirs.
static uint64_t copiedBits(const RuntimeValue &value) {
  auto wide = [](const APInt &v) -> uint64_t {
    return v.getBitWidth() > 64 ? v.getBitWidth() : 0;
  };
  switch (value.getKind()) {
  case RuntimeValue::Kind::Int:
    return wide(value.getInt());
  case RuntimeValue::Kind::Bits:
    return wide(value.getBits());
  case RuntimeValue::Kind::Real:
    return wide(value.getReal().numerator) + wide(value.getReal().denominator);
  default:
    return 0;
  }
}

/// Checks that an array of copies of an element fits the resource limits.
bool Evaluator::checkArraySize(uint64_t length, const RuntimeValue &element,
                               Location loc) {
  if (length > options.maxLength)
    return resourceError(loc, "an array exceeds the length limit");
  uint64_t bits = copiedBits(element);
  if (bits && length > options.maxArrayBits / bits)
    return resourceError(loc, "an array exceeds the bit limit");
  return true;
}

SmallVector<RuntimeValue> Evaluator::values(ValueRange range) {
  SmallVector<RuntimeValue> result;
  for (Value v : range)
    result.push_back(get(v));
  return result;
}

void Evaluator::enter(Block *block, ArrayRef<RuntimeValue> args) {
  Frame &frame = stack.back();
  for (auto [arg, value] : llvm::zip(block->getArguments(), args))
    frame.values[arg] = value;
  frame.ip = block->begin();
}

bool Evaluator::branch(Block *dest, ValueRange operands) {
  enter(dest, values(operands));
  return true;
}

bool Evaluator::runFrames() {
  while (!stack.empty()) {
    if (++steps > options.maxSteps)
      return resourceError(stack.back().ip->getLoc(),
                           "the operation budget is exhausted");
    Operation &op = *stack.back().ip++;
    if (!execute(op))
      return false;
  }
  return true;
}

bool Evaluator::call(Operation *op, StringRef callee,
                     ArrayRef<RuntimeValue> args) {
  auto func = symbols.lookup<func::FuncOp>(callee);
  if (!func)
    return internalError(op->getLoc(),
                         "call to an unknown function @" + callee);
  if (func.isExternal())
    return internalError(op->getLoc(),
                         "call to @" + callee + ", which has no body");
  if (stack.size() >= options.maxDepth)
    return resourceError(op->getLoc(), "the call depth limit is reached");
  unsigned depth = active[func] + 1;
  if (!checkRecursionLimit(func, depth, op->getLoc()))
    return false;
  active[func] = depth;
  stack.back().pending = op;
  stack.push_back(Frame{func, {}, {}, nullptr});
  enter(&func.getBody().front(), args);
  return true;
}

/// Checks that a function may have the given number of active calls.
bool Evaluator::checkRecursionLimit(func::FuncOp func, unsigned depth,
                                    Location loc) {
  Attribute limitAttr = func->getAttr("isa.recurse_limit");
  if (!limitAttr)
    return true;
  std::optional<APInt> limit;
  if (auto value = dyn_cast<ap::IntAttr>(limitAttr))
    limit = value.getValue();
  else if (auto ref = dyn_cast<FlatSymbolRefAttr>(limitAttr)) {
    auto cell = globals.find(ref.getAttr());
    if (cell != globals.end() &&
        cell->second->value.getKind() == RuntimeValue::Kind::Int)
      limit = cell->second->value.getInt();
  }
  if (!limit)
    return internalError(loc,
                         "invalid recursion limit of @" + func.getSymName());
  if (num::compare(num::integer(depth), *limit) > 0)
    return dynamicError(loc, "LE", "recursion limit reached");
  return true;
}

bool Evaluator::ret(ArrayRef<RuntimeValue> results) {
  SmallVector<RuntimeValue> copy(results);
  Operation *owner = stack.back().owner;
  if (isa<func::FuncOp>(owner))
    --active[owner];
  stack.pop_back();
  if (stack.empty()) {
    returned = std::move(copy);
    return true;
  }
  Frame &caller = stack.back();
  Operation *pending = caller.pending;
  caller.pending = nullptr;
  for (auto [r, v] : llvm::zip(pending->getResults(), copy))
    caller.values[r] = v;
  if (auto invoke = dyn_cast<ISA::InvokeOp>(pending))
    return branch(invoke.getNormalDest(), invoke.getNormalDestOperands());
  return true;
}

bool Evaluator::raise(RuntimeValue exception, Location loc) {
  while (true) {
    Operation *owner = stack.back().owner;
    if (isa<func::FuncOp>(owner))
      --active[owner];
    stack.pop_back();
    if (stack.empty())
      return dynamicError(loc, "UE",
                          "uncaught exception " +
                              exception.getExceptionType().getValue());
    Frame &caller = stack.back();
    Operation *pending = caller.pending;
    caller.pending = nullptr;
    if (auto invoke = dyn_cast<ISA::InvokeOp>(pending)) {
      SmallVector<RuntimeValue> args{exception};
      args.append(values(invoke.getUnwindDestOperands()));
      enter(invoke.getUnwindDest(), args);
      return true;
    }
  }
}

//===----------------------------------------------------------------------===//
// Unspecified values
//===----------------------------------------------------------------------===//

APInt Evaluator::randomBelow(const APInt &bound) {
  unsigned width = bound.getActiveBits() + 64;
  APInt value(width, 0);
  for (unsigned i = 0; i < width; i += 64)
    value.insertBits(APInt(64, random()).trunc(std::min(64u, width - i)), i);
  return value.urem(bound.zext(width)).trunc(bound.getBitWidth());
}

/// Advances past the shape operands and integers of a type.
static void skipShape(Type type, ArrayRef<int64_t> ranges, size_t &operand,
                      size_t &integer) {
  if (isa<ap::IntType>(type)) {
    operand += 2 * ranges[integer++];
  } else if (isa<ap::BitsType>(type)) {
    ++operand;
  } else if (auto array = dyn_cast<ISA::ArrayType>(type)) {
    ++operand;
    skipShape(array.getElementType(), ranges, operand, integer);
  } else if (auto structType = dyn_cast<circt::hw::StructType>(type)) {
    for (auto field : structType.getElements())
      skipShape(field.type, ranges, operand, integer);
  }
}

std::optional<RuntimeValue>
Evaluator::arbitrary(Type type, ArrayRef<RuntimeValue> shape,
                     ArrayRef<int64_t> ranges, size_t &operand, size_t &integer,
                     Location loc) {
  auto fail = [&](const Twine &message) -> std::optional<RuntimeValue> {
    internalError(loc, message);
    return std::nullopt;
  };
  auto size = [&](const RuntimeValue &v,
                  uint64_t limit) -> std::optional<uint64_t> {
    if (v.getKind() != RuntimeValue::Kind::Int || v.getInt().isNegative()) {
      internalError(loc, "ARBITRARY with an invalid shape");
      return std::nullopt;
    }
    std::optional<uint64_t> n = num::asSmall(v.getInt(), limit);
    if (!n)
      resourceError(loc, "ARBITRARY exceeds a size limit");
    return n;
  };
  if (isa<ap::IntType>(type)) {
    int64_t count = ranges[integer++];
    if (count == 0)
      return RuntimeValue::integer(
          options.seed ? num::integer(int64_t(random() % 2001) - 1000)
                       : APInt(1, 0));
    SmallVector<std::pair<APInt, APInt>> nonEmpty;
    for (int64_t k = 0; k < count; ++k) {
      const RuntimeValue &low = shape[operand++];
      const RuntimeValue &high = shape[operand++];
      if (low.getKind() != RuntimeValue::Kind::Int ||
          high.getKind() != RuntimeValue::Kind::Int)
        return fail("ARBITRARY with an invalid shape");
      if (num::compare(low.getInt(), high.getInt()) <= 0)
        nonEmpty.push_back({low.getInt(), high.getInt()});
    }
    if (nonEmpty.empty())
      return fail("ARBITRARY of an empty integer type");
    if (!options.seed)
      return RuntimeValue::integer(nonEmpty.front().first);
    auto [low, high] = nonEmpty[random() % nonEmpty.size()];
    APInt span = num::add(num::sub(high, low), num::integer(1));
    APInt offset = randomBelow(span.zext(span.getBitWidth() + 1));
    return RuntimeValue::integer(
        num::add(low, offset.zext(offset.getBitWidth() + 1)));
  }
  if (isa<ap::BitsType>(type)) {
    std::optional<uint64_t> width = size(shape[operand++], options.maxBits);
    if (!width)
      return std::nullopt;
    APInt bits(*width, 0);
    if (options.seed)
      for (uint64_t i = 0; i < *width; ++i)
        if (random() & 1)
          bits.setBit(i);
    return RuntimeValue::bits(bits);
  }
  if (auto array = dyn_cast<ISA::ArrayType>(type)) {
    std::optional<uint64_t> length = size(shape[operand++], options.maxLength);
    if (!length)
      return std::nullopt;
    size_t elementOperand = operand, elementInteger = integer;
    Elements elements;
    for (uint64_t i = 0; i < *length; ++i) {
      operand = elementOperand;
      integer = elementInteger;
      if (i > 0 && !options.seed) {
        elements.push_back(elements.front());
        continue;
      }
      std::optional<RuntimeValue> element = arbitrary(
          array.getElementType(), shape, ranges, operand, integer, loc);
      if (!element)
        return std::nullopt;
      if (i == 0 && !checkArraySize(*length, *element, loc))
        return std::nullopt;
      elements.push_back(std::move(*element));
    }
    operand = elementOperand;
    integer = elementInteger;
    skipShape(array.getElementType(), ranges, operand, integer);
    return RuntimeValue::aggregate(std::move(elements));
  }
  if (auto structType = dyn_cast<circt::hw::StructType>(type)) {
    Elements fields;
    for (auto field : structType.getElements()) {
      std::optional<RuntimeValue> value =
          arbitrary(field.type, shape, ranges, operand, integer, loc);
      if (!value)
        return std::nullopt;
      fields.push_back(std::move(*value));
    }
    return RuntimeValue::aggregate(std::move(fields));
  }
  if (type.isInteger(1))
    return RuntimeValue::boolean(options.seed && (random() & 1));
  if (isa<ap::RealType>(type))
    return RuntimeValue::real({APInt(1, 0), num::integer(1)});
  if (isa<ISA::StringType>(type))
    return RuntimeValue::string("");
  if (auto enumType = dyn_cast<ISA::EnumType>(type))
    return RuntimeValue::label(
        options.seed ? random() % enumType.getLabels().size() : 0);
  return fail("ARBITRARY of an unsupported type");
}

//===----------------------------------------------------------------------===//
// Operations
//===----------------------------------------------------------------------===//

std::optional<RuntimeValue> Evaluator::constant(Attribute attr, Type type,
                                                Location loc) {
  if (auto value = dyn_cast<ap::IntAttr>(attr))
    return RuntimeValue::integer(value.getValue());
  if (auto value = dyn_cast<ap::BitsAttr>(attr))
    return RuntimeValue::bits(value.getValue());
  if (auto value = dyn_cast<ap::RealAttr>(attr))
    return RuntimeValue::real({value.getNumerator(), value.getDenominator()});
  if (auto value = dyn_cast<IntegerAttr>(attr); value && type.isInteger(1))
    return RuntimeValue::boolean(value.getValue().getBoolValue());
  if (auto value = dyn_cast<StringAttr>(attr)) {
    if (isa<ISA::StringType>(type))
      return RuntimeValue::string(value.str());
    if (auto enumType = dyn_cast<ISA::EnumType>(type))
      if (std::optional<unsigned> index =
              enumType.getLabelIndex(value.getValue()))
        return RuntimeValue::label(*index);
  }
  if (auto fields = dyn_cast<ArrayAttr>(attr)) {
    SmallVector<Type> types;
    if (auto structType = dyn_cast<circt::hw::StructType>(type))
      for (auto field : structType.getElements())
        types.push_back(field.type);
    else if (auto array = dyn_cast<ISA::ArrayType>(type))
      types.append(fields.size(), array.getElementType());
    if (types.size() == fields.size()) {
      Elements elements;
      for (auto [field, fieldType] : llvm::zip(fields, types)) {
        std::optional<RuntimeValue> value = constant(field, fieldType, loc);
        if (!value)
          return std::nullopt;
        elements.push_back(std::move(*value));
      }
      return RuntimeValue::aggregate(std::move(elements));
    }
  }
  internalError(loc, "unsupported constant");
  return std::nullopt;
}

bool Evaluator::checkFact(Operation *op, bool holds) {
  if (!holds)
    return internalError(op->getLoc(),
                         "violated fact in " + op->getName().getStringRef());
  return true;
}

/// Returns whether an operation propagates unspecified operands to its
/// results instead of observing them or deciding its result without them.
static bool propagatesUnspecified(Operation &op) {
  return op.getNumResults() > 0 && isMemoryEffectFree(&op) &&
         !isa<arith::SelectOp, arith::AndIOp, arith::OrIOp, ap::IntAssumeOp,
              ap::BitsAssumeWidthOp, ISA::ArrayAssumeLengthOp>(op);
}

bool Evaluator::execute(Operation &op) {
  auto unspecified = [&](Value v) { return get(v).isUnspecified(); };
  auto poison = [&](Value v) { return get(v).isPoison(); };
  if (propagatesUnspecified(op) && llvm::any_of(op.getOperands(), unspecified))
    return setUnspecified(&op, llvm::any_of(op.getOperands(), poison));

  auto I = [&](Value v) -> const APInt & { return get(v).getInt(); };
  auto Bv = [&](Value v) -> const APInt & { return get(v).getBits(); };
  auto R = [&](Value v) -> const num::Rational & { return get(v).getReal(); };
  auto B = [&](Value v) { return get(v).getBool(); };
  auto integer = [&](Operation *o, const APInt &v) {
    return set(o->getResult(0), RuntimeValue::integer(v));
  };
  auto bits = [&](Operation *o, APInt v) {
    return set(o->getResult(0), RuntimeValue::bits(std::move(v)));
  };
  auto real = [&](Operation *o, num::Rational v) {
    return set(o->getResult(0), RuntimeValue::real(std::move(v)));
  };
  auto boolean = [&](Operation *o, bool v) {
    return set(o->getResult(0), RuntimeValue::boolean(v));
  };
  auto maybeInt = [&](Operation *o, std::optional<APInt> v) {
    return v ? integer(o, *v) : setUnspecified(o);
  };
  auto observe = [&](Value v, StringRef what) {
    if (!get(v).isUnspecified())
      return true;
    return internalError(v.getLoc(), "unspecified value observed by " + what);
  };
  auto sameWidth = [&](Value a, Value b) {
    return Bv(a).getBitWidth() == Bv(b).getBitWidth();
  };

  return llvm::TypeSwitch<Operation *, bool>(&op)
      // Integers.
      .Case([&](ap::IntConstantOp o) {
        return integer(o, o.getValue().getValue());
      })
      .Case([&](ap::IntAddOp o) {
        return integer(o, num::add(I(o.getLhs()), I(o.getRhs())));
      })
      .Case([&](ap::IntSubOp o) {
        return integer(o, num::sub(I(o.getLhs()), I(o.getRhs())));
      })
      .Case([&](ap::IntMulOp o) {
        return integer(o, num::mul(I(o.getLhs()), I(o.getRhs())));
      })
      .Case([&](ap::IntNegOp o) {
        return integer(o, num::neg(I(o.getOperand())));
      })
      .Case([&](ap::IntDivOp o) {
        return maybeInt(o, num::div(I(o.getLhs()), I(o.getRhs())));
      })
      .Case([&](ap::IntFDivOp o) {
        return maybeInt(o, num::fdiv(I(o.getLhs()), I(o.getRhs())));
      })
      .Case([&](ap::IntModOp o) {
        return maybeInt(o, num::mod(I(o.getLhs()), I(o.getRhs())));
      })
      .Case([&](ap::IntPowOp o) {
        if (I(o.getRhs()).isNegative())
          return setUnspecified(o);
        std::optional<APInt> v =
            num::pow(I(o.getLhs()), I(o.getRhs()), options.maxBits);
        if (!v)
          return resourceError(o.getLoc(), "a power exceeds the bit limit");
        return integer(o, *v);
      })
      .Case([&](ap::IntShlOp o) {
        if (I(o.getRhs()).isNegative())
          return setUnspecified(o);
        std::optional<APInt> v =
            num::shl(I(o.getLhs()), I(o.getRhs()), options.maxBits);
        if (!v)
          return resourceError(o.getLoc(), "a shift exceeds the bit limit");
        return integer(o, *v);
      })
      .Case([&](ap::IntShrOp o) {
        return maybeInt(o, num::shr(I(o.getLhs()), I(o.getRhs())));
      })
      .Case([&](ap::IntCmpOp o) {
        return boolean(
            o, num::evaluate(o.getPredicate(),
                             num::compare(I(o.getLhs()), I(o.getRhs()))));
      })
      .Case([&](ap::IntExtractOp o) {
        const APInt &lo = I(o.getLo()), &width = I(o.getWidth());
        if (lo.isNegative() || width.isNegative())
          return setUnspecified(o);
        std::optional<APInt> v =
            num::intExtract(I(o.getValue()), lo, width, options.maxBits);
        if (!v)
          return resourceError(o.getLoc(), "a slice exceeds the bit limit");
        return bits(o, *v);
      })
      .Case([&](ap::IntFloorLog2Op o) {
        return maybeInt(o, num::floorLog2(I(o.getOperand())));
      })
      .Case([&](ap::IntAssumeOp o) {
        if (options.checkFacts) {
          if (!observe(o.getValue(), "a fact"))
            return false;
          for (Value bound : o.getBounds())
            if (!observe(bound, "a fact"))
              return false;
          const APInt &v = I(o.getValue());
          auto bounds = o.getBounds();
          bool holds = false;
          for (size_t k = 0; k + 1 < bounds.size(); k += 2)
            holds |= num::compare(I(bounds[k]), v) <= 0 &&
                     num::compare(v, I(bounds[k + 1])) <= 0;
          if (!checkFact(o, holds))
            return false;
        }
        return set(o, get(o.getValue()));
      })
      // Bitvectors.
      .Case([&](ap::BitsConstantOp o) {
        return bits(o, o.getValue().getValue());
      })
      .Case([&](ap::BitsWidthOp o) {
        return integer(o, APInt(64, Bv(o.getOperand()).getBitWidth()));
      })
      .Case<ap::BitsAddOp, ap::BitsSubOp, ap::BitsAndOp, ap::BitsOrOp,
            ap::BitsXorOp>([&](auto o) {
        Value lhs = o.getLhs(), rhs = o.getRhs();
        if (!sameWidth(lhs, rhs))
          return setUnspecified(o);
        const APInt &a = Bv(lhs), &b = Bv(rhs);
        using Op = std::decay_t<decltype(o)>;
        if constexpr (std::is_same_v<Op, ap::BitsAddOp>)
          return bits(o, a + b);
        else if constexpr (std::is_same_v<Op, ap::BitsSubOp>)
          return bits(o, a - b);
        else if constexpr (std::is_same_v<Op, ap::BitsAndOp>)
          return bits(o, a & b);
        else if constexpr (std::is_same_v<Op, ap::BitsOrOp>)
          return bits(o, a | b);
        else
          return bits(o, a ^ b);
      })
      .Case([&](ap::BitsNotOp o) { return bits(o, ~Bv(o.getOperand())); })
      .Case([&](ap::BitsCmpOp o) {
        if (!sameWidth(o.getLhs(), o.getRhs()))
          return setUnspecified(o);
        return boolean(o,
                       num::evaluate(o.getPredicate(),
                                     Bv(o.getLhs()) == Bv(o.getRhs()) ? 0 : 1));
      })
      .Case([&](ap::BitsConcatOp o) {
        uint64_t width = 0;
        for (Value input : o.getInputs())
          width += Bv(input).getBitWidth();
        if (width > options.maxBits)
          return resourceError(o.getLoc(),
                               "a concatenation exceeds the bit limit");
        APInt result = APInt::getZeroWidth();
        for (Value input : o.getInputs()) {
          const APInt &part = Bv(input);
          if (part.getBitWidth() == 0)
            continue;
          result = result.getBitWidth() ? result.concat(part) : part;
        }
        return bits(o, result);
      })
      .Case([&](ap::BitsExtractOp o) {
        std::optional<APInt> v =
            num::extract(Bv(o.getInput()), I(o.getLo()), I(o.getWidth()));
        return v ? bits(o, *v) : setUnspecified(o);
      })
      .Case([&](ap::BitsInsertOp o) {
        std::optional<APInt> v =
            num::insert(Bv(o.getInput()), I(o.getLo()), Bv(o.getValue()));
        return v ? bits(o, *v) : setUnspecified(o);
      })
      .Case([&](ap::BitsToUIntOp o) {
        return integer(o, num::toUInt(Bv(o.getOperand())));
      })
      .Case([&](ap::BitsToSIntOp o) {
        return maybeInt(o, num::toSInt(Bv(o.getOperand())));
      })
      .Case([&](ap::BitsAssumeWidthOp o) {
        if (options.checkFacts) {
          if (!observe(o.getInput(), "a fact") ||
              !observe(o.getWidth(), "a fact"))
            return false;
          if (!checkFact(
                  o, num::compare(num::integer(Bv(o.getInput()).getBitWidth()),
                                  I(o.getWidth())) == 0))
            return false;
        }
        return set(o, get(o.getInput()));
      })
      // Reals.
      .Case([&](ap::RealConstantOp o) {
        return real(
            o, {o.getValue().getNumerator(), o.getValue().getDenominator()});
      })
      .Case([&](ap::RealAddOp o) {
        return real(o, num::add(R(o.getLhs()), R(o.getRhs())));
      })
      .Case([&](ap::RealSubOp o) {
        return real(o, num::sub(R(o.getLhs()), R(o.getRhs())));
      })
      .Case([&](ap::RealMulOp o) {
        return real(o, num::mul(R(o.getLhs()), R(o.getRhs())));
      })
      .Case(
          [&](ap::RealNegOp o) { return real(o, num::neg(R(o.getOperand()))); })
      .Case([&](ap::RealDivOp o) {
        std::optional<num::Rational> v = num::div(R(o.getLhs()), R(o.getRhs()));
        return v ? real(o, *v) : setUnspecified(o);
      })
      .Case([&](ap::RealPowOp o) {
        const num::Rational &base = R(o.getLhs());
        const APInt &exponent = I(o.getRhs());
        if (exponent.isNegative() && base.numerator.isZero())
          return setUnspecified(o);
        std::optional<num::Rational> v =
            num::pow(base, exponent, options.maxBits);
        if (!v)
          return resourceError(o.getLoc(), "a power exceeds the bit limit");
        return real(o, *v);
      })
      .Case([&](ap::RealCmpOp o) {
        return boolean(
            o, num::evaluate(o.getPredicate(),
                             num::compare(R(o.getLhs()), R(o.getRhs()))));
      })
      .Case([&](ap::RealFromIntOp o) {
        return real(o, {I(o.getOperand()), num::integer(1)});
      })
      .Case([&](ap::RealFloorOp o) {
        return integer(o, num::round(R(o.getOperand()), APInt::Rounding::DOWN));
      })
      .Case([&](ap::RealCeilOp o) {
        return integer(o, num::round(R(o.getOperand()), APInt::Rounding::UP));
      })
      .Case([&](ap::RealTruncOp o) {
        return integer(
            o, num::round(R(o.getOperand()), APInt::Rounding::TOWARD_ZERO));
      })
      // Booleans and selection.
      .Case([&](arith::ConstantOp o) {
        auto value = dyn_cast<IntegerAttr>(o.getValue());
        if (!value || !value.getType().isInteger(1))
          return internalError(o.getLoc(), "unsupported arith.constant");
        return boolean(o, value.getValue().getBoolValue());
      })
      .Case<arith::AndIOp, arith::OrIOp>([&](auto o) {
        // An unspecified operand holds some boolean, so the result is known
        // whenever the other operand decides it.
        bool absorbing = !std::is_same_v<decltype(o), arith::AndIOp>;
        const RuntimeValue &lhs = get(o.getLhs()), &rhs = get(o.getRhs());
        if (lhs.isPoison() || rhs.isPoison())
          return setUnspecified(o, /*poison=*/true);
        if ((!lhs.isUnspecified() && lhs.getBool() == absorbing) ||
            (!rhs.isUnspecified() && rhs.getBool() == absorbing))
          return boolean(o, absorbing);
        if (lhs.isUnspecified() || rhs.isUnspecified())
          return setUnspecified(o);
        return boolean(o, !absorbing);
      })
      .Case([&](arith::XOrIOp o) {
        return boolean(o, B(o.getLhs()) != B(o.getRhs()));
      })
      .Case([&](arith::CmpIOp o) {
        APInt a(1, B(o.getLhs())), b(1, B(o.getRhs()));
        return boolean(o, arith::applyCmpPredicate(o.getPredicate(), a, b));
      })
      .Case([&](arith::SelectOp o) {
        const RuntimeValue &c = get(o.getCondition());
        if (c.isUnspecified())
          return setUnspecified(o, c.isPoison());
        return set(o, get(c.getBool() ? o.getTrueValue() : o.getFalseValue()));
      })
      .Case([&](ub::PoisonOp o) { return setUnspecified(o, /*poison=*/true); })
      // Structures.
      .Case([&](circt::hw::AggregateConstantOp o) {
        std::optional<RuntimeValue> value =
            constant(o.getFieldsAttr(), o.getType(), o.getLoc());
        return value && set(o, std::move(*value));
      })
      .Case([&](circt::hw::StructCreateOp o) {
        SmallVector<RuntimeValue> fields = values(o.getInput());
        return set(
            o, RuntimeValue::aggregate(Elements(fields.begin(), fields.end())));
      })
      .Case([&](circt::hw::StructExtractOp o) {
        return set(o, get(o.getInput()).getElements()[o.getFieldIndex()]);
      })
      .Case([&](circt::hw::StructInjectOp o) {
        RuntimeValue value = get(o.getInput());
        value.getMutableElements()[o.getFieldIndex()] = get(o.getNewValue());
        return set(o, std::move(value));
      })
      .Case([&](circt::hw::StructExplodeOp o) {
        ArrayRef<RuntimeValue> fields = get(o.getInput()).getElements();
        for (auto [r, v] : llvm::zip(o.getResults(), fields))
          if (!set(r, v))
            return false;
        return true;
      })
      // Storage.
      .Case([&](var::LocalOp o) {
        auto cell = std::make_shared<Cell>();
        cell->value = RuntimeValue::poison();
        return set(o, RuntimeValue::ref(std::move(cell)));
      })
      .Case([&](var::LoadOp o) {
        if (!observe(o.getRef(), "a load"))
          return false;
        return set(o, get(o.getRef()).getCell().value);
      })
      .Case([&](var::StoreOp o) {
        if (!observe(o.getRef(), "a store"))
          return false;
        Cell &cell = get(o.getRef()).getCell();
        if (cell.global && !observe(o.getValue(), "a store to a global"))
          return false;
        cell.value = get(o.getValue());
        return true;
      })
      .Case([&](var::GlobalRefOp o) {
        auto cell = globals.find(o.getGlobalAttr().getAttr());
        if (cell == globals.end())
          return internalError(o.getLoc(), "reference to an unknown global");
        return set(o, RuntimeValue::ref(cell->second));
      })
      .Case([&](var::YieldOp o) { return ret({get(o.getValue())}); })
      // Control flow and calls.
      .Case([&](cf::BranchOp o) {
        return branch(o.getDest(), o.getDestOperands());
      })
      .Case([&](cf::CondBranchOp o) {
        if (!observe(o.getCondition(), "a branch"))
          return false;
        if (B(o.getCondition()))
          return branch(o.getTrueDest(), o.getTrueDestOperands());
        return branch(o.getFalseDest(), o.getFalseDestOperands());
      })
      .Case([&](func::CallOp o) {
        return call(o, o.getCallee(), values(o.getOperands()));
      })
      .Case([&](func::ReturnOp o) { return ret(values(o.getOperands())); })
      .Case([&](ISA::InvokeOp o) {
        return call(o, o.getCallee(), values(o.getCalleeOperands()));
      })
      // Errors and nondeterminism.
      .Case([&](ISA::AssertOp o) {
        if (!observe(o.getCondition(), "an assertion"))
          return false;
        if (B(o.getCondition()))
          return true;
        return dynamicError(o.getLoc(), ISA::stringifyErrorCode(o.getCode()),
                            o.getMessage());
      })
      .Case([&](ISA::UnreachableOp o) {
        return dynamicError(o.getLoc(), ISA::stringifyErrorCode(o.getCode()),
                            o.getMessage());
      })
      .Case([&](ISA::ArbitraryOp o) {
        for (Value v : o.getShape())
          if (!observe(v, "ARBITRARY"))
            return false;
        SmallVector<RuntimeValue> shape = values(o.getShape());
        SmallVector<int64_t> ranges;
        if (o.getRanges())
          ranges.append(o.getRanges()->begin(), o.getRanges()->end());
        size_t operand = 0, integer = 0;
        std::optional<RuntimeValue> value =
            arbitrary(o.getType(), shape, ranges, operand, integer, o.getLoc());
        return value && set(o, std::move(*value));
      })
      .Case([&](ISA::PrintOp o) {
        for (Value v : o.getArgs())
          if (!observe(v, "a print"))
            return false;
        if (o.getDebug())
          out.flush();
        llvm::raw_ostream &os = o.getDebug() ? err : out;
        for (auto [i, v] : llvm::enumerate(o.getArgs())) {
          if (o.getDebug() && i > 0)
            os << " ";
          printValue(os, get(v), v.getType());
        }
        if (o.getNewline() || o.getDebug())
          os << "\n";
        return true;
      })
      // Strings and enumerations.
      .Case([&](ISA::StringConstantOp o) {
        return set(o, RuntimeValue::string(o.getValue().str()));
      })
      .Case([&](ISA::StringConcatOp o) {
        return set(o, RuntimeValue::string((get(o.getLhs()).getString() +
                                            get(o.getRhs()).getString())
                                               .str()));
      })
      .Case([&](ISA::StringEqOp o) {
        return boolean(o, get(o.getLhs()).getString() ==
                              get(o.getRhs()).getString());
      })
      .Case([&](ISA::ToStringOp o) {
        std::string text;
        llvm::raw_string_ostream os(text);
        printValue(os, get(o.getValue()), o.getValue().getType());
        return set(o, RuntimeValue::string(std::move(text)));
      })
      .Case([&](ISA::EnumConstantOp o) {
        std::optional<unsigned> index =
            cast<ISA::EnumType>(o.getType()).getLabelIndex(o.getLabel());
        return set(o, RuntimeValue::label(*index));
      })
      .Case([&](ISA::EnumEqOp o) {
        return boolean(o, get(o.getLhs()).getLabel() ==
                              get(o.getRhs()).getLabel());
      })
      .Case([&](ISA::EnumIndexOp o) {
        return integer(o, APInt(64, get(o.getValue()).getLabel()));
      })
      // Arrays.
      .Case([&](ISA::ArrayFillOp o) {
        const APInt &length = I(o.getLength());
        if (length.isNegative())
          return setUnspecified(o);
        std::optional<uint64_t> n = num::asSmall(length, options.maxLength);
        if (!n)
          return resourceError(o.getLoc(), "an array exceeds the length limit");
        if (!checkArraySize(*n, get(o.getValue()), o.getLoc()))
          return false;
        return set(o, RuntimeValue::aggregate(Elements(*n, get(o.getValue()))));
      })
      .Case([&](ISA::ArrayLengthOp o) {
        return integer(o, APInt(64, get(o.getArray()).getElements().size()));
      })
      .Case([&](ISA::ArrayGetOp o) {
        ArrayRef<RuntimeValue> elements = get(o.getArray()).getElements();
        std::optional<uint64_t> i =
            num::asSmall(I(o.getIndex()), elements.size());
        if (!i || *i >= elements.size())
          return setUnspecified(o);
        return set(o, elements[*i]);
      })
      .Case([&](ISA::ArraySetOp o) {
        RuntimeValue array = get(o.getArray());
        std::optional<uint64_t> i =
            num::asSmall(I(o.getIndex()), array.getElements().size());
        if (!i || *i >= array.getElements().size())
          return setUnspecified(o);
        array.getMutableElements()[*i] = get(o.getValue());
        return set(o, std::move(array));
      })
      .Case([&](ISA::ArrayAssumeLengthOp o) {
        if (options.checkFacts) {
          if (!observe(o.getArray(), "a fact") ||
              !observe(o.getLength(), "a fact"))
            return false;
          APInt length(64, get(o.getArray()).getElements().size());
          if (!checkFact(o, num::compare(num::normalize(length.zext(65)),
                                         I(o.getLength())) == 0))
            return false;
        }
        return set(o, get(o.getArray()));
      })
      // Exceptions.
      .Case([&](ISA::ExceptionCreateOp o) {
        return set(o,
                   RuntimeValue::exception(o.getExceptionTypeAttr().getAttr(),
                                           get(o.getPayload())));
      })
      .Case([&](ISA::ExceptionIsOp o) {
        return boolean(o, get(o.getException()).getExceptionType() ==
                              o.getExceptionTypeAttr().getAttr());
      })
      .Case([&](ISA::ExceptionPayloadOp o) {
        const RuntimeValue &e = get(o.getException());
        if (e.getExceptionType() != o.getExceptionTypeAttr().getAttr())
          return setUnspecified(o);
        return set(o, e.getPayload());
      })
      .Case([&](ISA::ThrowOp o) {
        if (!observe(o.getException(), "a throw"))
          return false;
        return raise(get(o.getException()), o.getLoc());
      })
      .Default([&](Operation *o) {
        return internalError(o->getLoc(), "unsupported operation " +
                                              o->getName().getStringRef());
      });
}

//===----------------------------------------------------------------------===//
// Program
//===----------------------------------------------------------------------===//

EvaluationResult Evaluator::run() {
  auto main = symbols.lookup<func::FuncOp>("main");
  if (!main || main.isExternal() || main.getNumArguments() != 0) {
    dynamicError(module.getLoc(), "NEP", "no function main to run");
    return result;
  }
  for (auto global : module.getOps<var::GlobalOp>()) {
    auto cell = std::make_shared<Cell>();
    cell->global = global.getSymNameAttr();
    globals[global.getSymNameAttr()] = cell;
  }
  for (auto global : module.getOps<var::GlobalOp>()) {
    stack.push_back(Frame{global, {}, {}, nullptr});
    enter(&global.getInitializer().front(), {});
    if (!runFrames())
      return result;
    if (returned.empty() || returned.front().isUnspecified()) {
      internalError(global.getLoc(),
                    "unspecified initial value of @" + global.getSymName());
      return result;
    }
    globals[global.getSymNameAttr()]->value = returned.front();
  }
  if (!checkRecursionLimit(main, 1, main.getLoc()))
    return result;
  stack.push_back(Frame{main, {}, {}, nullptr});
  active[main] = 1;
  enter(&main.getBody().front(), {});
  if (!runFrames())
    return result;
  if (returned.size() != 1 ||
      returned.front().getKind() != RuntimeValue::Kind::Int) {
    internalError(main.getLoc(), "main returned no integer");
    return result;
  }
  return {Outcome::Exit,
          returned.front().getInt().sextOrTrunc(64).getSExtValue()};
}

EvaluationResult isakit::spec::evaluate(ModuleOp module,
                                        const EvaluatorOptions &options,
                                        llvm::raw_ostream &out,
                                        llvm::raw_ostream &err) {
  Evaluator evaluator(module, options, out, err);
  return evaluator.run();
}
