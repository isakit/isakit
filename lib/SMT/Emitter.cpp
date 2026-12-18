//===- Emitter.cpp - SMT-LIB relations of the static IR -------------------===//
//
// The emitter converts a root to a function over SMT sorts and inlines its
// body into a solver scope whose declared constants stand for the state
// before and after the root, the environment before and after it, the
// instruction, and the implementation choices. One assertion relates the
// outputs to the inputs, and ExportSMTLIB prints the scope after a header with
// the logic and the labels of the enumerations.
//
//===----------------------------------------------------------------------===//

#include "isakit/SMT/Emitter.h"
#include "Conversion.h"
#include "isakit/Dialect/AP/AP.h"
#include "isakit/Model/Model.h"
#include "isakit/Support/Version.h"

#include "circt/Dialect/HW/HWDialect.h"
#include "circt/Dialect/HW/HWTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/SMT/IR/SMTOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/IRMapping.h"
#include "mlir/Target/SMTLIB/ExportSMTLIB.h"
#include "llvm/ADT/StringSet.h"

#include <map>

using namespace mlir;
using namespace isakit::model;
using namespace isakit::smtlib;
namespace ISA = isakit::isa;
namespace hw = circt::hw;
using llvm::APInt;

namespace {

/// An argument or result of a root before conversion.
struct Port {
  std::string name;
  Type type;
  std::optional<Bounds> range;
};

class Emitter {
public:
  Emitter(ModuleOp module, const EmitOptions &options, llvm::raw_ostream &err)
      : module(module), options(options), err(err) {}

  LogicalResult run(llvm::raw_ostream &os);

private:
  ModuleOp module;
  const EmitOptions &options;
  llvm::raw_ostream &err;
  bool hadError = false;
  std::optional<Interface> iface;
  std::optional<SortConverter> converter;
  SmallVector<ISA::EnumType> enums;

  OpBuilder *builder = nullptr;
  Location loc = UnknownLoc::get(module.getContext());

  LogicalResult fail(Location at, const Twine &message);
  LogicalResult selectRoot(func::FuncOp &root);
  void collectEnums(Type type);
  void nameSymbols(func::FuncOp root);
  SmallVector<Value> declare(Type type, const std::string &name);
  Value constant(const APInt &value);
  void assumeLabels(Type type, ArrayRef<Value> &values,
                    SmallVectorImpl<Value> &assumptions);
  void assume(Type type, ArrayRef<Value> values,
              const std::optional<Bounds> &range,
              SmallVectorImpl<Value> &assumptions);
  void emitHeader(func::FuncOp root, Operation *solver, llvm::raw_ostream &os);
};

} // namespace

LogicalResult Emitter::fail(Location at, const Twine &message) {
  if (!hadError) {
    at->walk([&](Location l) {
      if (auto file = dyn_cast<FileLineColLoc>(l)) {
        err << file.getFilename().getValue() << ":" << file.getLine() << ":"
            << file.getColumn() << ": ";
        return WalkResult::interrupt();
      }
      return WalkResult::advance();
    });
    err << "smt error: " << message << "\n";
  }
  hadError = true;
  return failure();
}

/// Finds the root of the relation and removes the other functions.
LogicalResult Emitter::selectRoot(func::FuncOp &root) {
  SmallVector<func::FuncOp> funcs(module.getOps<func::FuncOp>());
  if (options.root.empty()) {
    if (funcs.size() != 1)
      return fail(module.getLoc(), "the module has " + Twine(funcs.size()) +
                                       " roots, and --root selects one");
    root = funcs.front();
  } else {
    for (func::FuncOp func : funcs)
      if (func.getSymName() == options.root)
        root = func;
    if (!root)
      return fail(module.getLoc(), "the module has no root " + options.root);
  }
  for (func::FuncOp func : funcs)
    if (func != root)
      func.erase();
  return success();
}

void Emitter::collectEnums(Type type) {
  if (auto enumType = dyn_cast<ISA::EnumType>(type)) {
    auto it = llvm::find_if(enums, [&](ISA::EnumType e) {
      return e.getName() == enumType.getName();
    });
    if (it == enums.end())
      enums.push_back(enumType);
    else if (*it != enumType)
      (void)fail(module.getLoc(),
                 "two enumerations are named " + enumType.getName().getValue());
    return;
  }
  if (auto array = dyn_cast<hw::ArrayType>(type)) {
    collectEnums(array.getElementType());
    return;
  }
  if (auto structType = dyn_cast<hw::StructType>(type))
    for (auto field : structType.getElements())
      collectEnums(field.type);
}

SmallVector<Value> Emitter::declare(Type type, const std::string &name) {
  SmallVector<std::string> names;
  sortNames(type, name, names);
  SmallVector<Value> values;
  for (auto [sort, n] : llvm::zip_equal(converter->sorts(type), names))
    values.push_back(smt::DeclareFunOp::create(*builder, loc, sort,
                                               builder->getStringAttr(n)));
  return values;
}

Value Emitter::constant(const APInt &value) {
  return smt::BVConstantOp::create(*builder, loc, value);
}

/// Takes the values of a type from the front of `values` and adds the
/// assumption that each enumeration among them holds one of its labels. The
/// elements of an array of several elements are not constrained.
void Emitter::assumeLabels(Type type, ArrayRef<Value> &values,
                           SmallVectorImpl<Value> &assumptions) {
  if (auto structType = dyn_cast<hw::StructType>(type)) {
    for (auto field : structType.getElements())
      assumeLabels(field.type, values, assumptions);
    return;
  }
  if (auto array = dyn_cast<hw::ArrayType>(type)) {
    if (array.getNumElements() == 1)
      assumeLabels(array.getElementType(), values, assumptions);
    else
      values = values.drop_front(converter->sorts(type).size());
    return;
  }
  unsigned count = converter->sorts(type).size();
  auto enumType = dyn_cast<ISA::EnumType>(type);
  if (enumType && count == 1) {
    unsigned width = converter->enumWidth(enumType);
    uint64_t size = converter->labels(enumType).size();
    if (size < (uint64_t(1) << width))
      assumptions.push_back(smt::BVCmpOp::create(
          *builder, loc, smt::BVCmpPredicate::ule, values.front(),
          constant(APInt(width, size - 1))));
  }
  values = values.drop_front(count);
}

/// Adds the assumptions that a bounded integer lies in its range and that its
/// enumerations hold labels.
void Emitter::assume(Type type, ArrayRef<Value> values,
                     const std::optional<Bounds> &range,
                     SmallVectorImpl<Value> &assumptions) {
  if (range) {
    Value v = values.front();
    unsigned width = cast<smt::BitVectorType>(v.getType()).getWidth();
    Value above =
        smt::BVCmpOp::create(*builder, loc, smt::BVCmpPredicate::sle,
                             constant(range->first.sextOrTrunc(width)), v);
    Value below =
        smt::BVCmpOp::create(*builder, loc, smt::BVCmpPredicate::sle, v,
                             constant(range->second.sextOrTrunc(width)));
    assumptions.push_back(smt::AndOp::create(*builder, loc, above, below));
  }
  assumeLabels(type, values, assumptions);
}

/// Names the functions of each cut and the constants of each choice. Cuts
/// with one name and different types get a number appended.
void Emitter::nameSymbols(func::FuncOp root) {
  std::map<std::string, std::string> cuts;
  llvm::StringSet<> used;
  unsigned choices = 0;
  root.walk([&](Operation *op) {
    std::string symbol;
    if (auto cut = dyn_cast<ISA::CutOp>(op)) {
      std::string base = symbolPart(cutName(cut));
      std::string key = cutName(cut);
      llvm::raw_string_ostream os(key);
      for (Type t : cut.getArgs().getTypes())
        os << " " << t;
      os << " ->";
      for (Type t : cut.getResultTypes())
        os << " " << t;
      auto [it, inserted] = cuts.insert({key, base});
      if (inserted)
        for (unsigned k = 1; !used.insert(it->second).second; ++k)
          it->second = base + "_" + std::to_string(k);
      symbol = "cut." + it->second;
    } else if (isa<ISA::ArbitraryOp>(op)) {
      symbol = "arb0." + symbolPart(root.getSymName()) + "." +
               std::to_string(choices++);
    } else {
      return;
    }
    op->setAttr(symbolAttr, StringAttr::get(op->getContext(), symbol));
  });
}

void Emitter::emitHeader(func::FuncOp root, Operation *solver,
                         llvm::raw_ostream &os) {
  bool arrays = false, functions = false;
  solver->walk([&](Operation *op) {
    for (Type type : op->getResultTypes()) {
      arrays |= isa<smt::ArrayType>(type);
      functions |= isa<smt::SMTFuncType, smt::SortType>(type);
    }
  });
  os << "; Generated by " << isakit::getVersion() << "\n";
  os << "; isakit model of " << root.getSymName() << "\n";
  if (root->hasAttr("isa.fixed"))
    os << "; This model takes zero for an ARBITRARY integer without a range, "
          "so it\n; holds for that choice only.\n";
  os << "(set-logic QF_" << (arrays ? "A" : "") << (functions ? "UF" : "")
     << "BV)\n";
  for (ISA::EnumType type : enums) {
    unsigned width = converter->enumWidth(type);
    for (auto [i, label] : llvm::enumerate(converter->labels(type))) {
      SmallString<32> bits;
      APInt(width, i).toStringUnsigned(bits, 2);
      os << "(define-fun " << symbolPart(type.getName().getValue()) << "."
         << symbolPart(label) << " () (_ BitVec " << width << ") #b"
         << std::string(width - bits.size(), '0') << bits << ")\n";
    }
  }
}

LogicalResult Emitter::run(llvm::raw_ostream &os) {
  func::FuncOp root;
  if (failed(selectRoot(root)))
    return failure();
  expandClmul(module);
  if (failed(prepare(module, "SMT")))
    return failure();

  Naming naming{symbolPart, [](StringRef, StringRef) { return false; }};
  FailureOr<Interface> collected =
      Interface::get(module, naming, [&](Location at, const Twine &message) {
        (void)fail(at, message);
      });
  if (failed(collected))
    return failure();
  iface = std::move(*collected);
  converter.emplace(iface->outcomes);

  SmallVector<Port> inputs, outputs;
  for (unsigned i = 0; i < root.getNumArguments(); ++i) {
    Port port{root.getArgAttrOfType<StringAttr>(i, "isa.input").str(),
              root.getArgumentTypes()[i], std::nullopt};
    if (auto range = root.getArgAttrOfType<ArrayAttr>(i, "isa.range"))
      port.range = {cast<isakit::ap::IntAttr>(range[0]).getValue(),
                    cast<isakit::ap::IntAttr>(range[1]).getValue()};
    inputs.push_back(std::move(port));
  }
  for (unsigned i = 0; i < root.getNumResults(); ++i)
    outputs.push_back(
        {root.getResultAttrOfType<StringAttr>(i, "isa.output").str(),
         root.getResultTypes()[i], std::nullopt});
  root.walk([&](Operation *op) {
    for (Type t : op->getResultTypes())
      collectEnums(t);
    for (Region &region : op->getRegions())
      for (Block &block : region)
        for (Type t : block.getArgumentTypes())
          collectEnums(t);
  });
  for (Type t : root.getArgumentTypes())
    collectEnums(t);
  for (Type t : root.getResultTypes())
    collectEnums(t);
  for (const StateField &field : iface->fields)
    collectEnums(field.type);
  if (hadError)
    return failure();
  // The label definitions start with those of Outcome.
  for (ISA::EnumType &type : enums)
    if (type.getName().getValue() == "Outcome")
      std::swap(type, enums.front());

  nameSymbols(root);
  // A root without cuts leaves the environment unchanged and has none.
  bool hasCuts = root.walk([](ISA::CutOp) { return WalkResult::interrupt(); })
                     .wasInterrupted();
  Type env = smt::SortType::get(module.getContext(), "Env");
  if (hasCuts)
    threadEnvironment(root, env);
  flattenControlFlow(root);
  if (failed(convertFunction(root, *converter)))
    return fail(root.getLoc(),
                "cannot convert " + root.getSymName() + " to SMT sorts");

  OwningOpRef<ModuleOp> out = ModuleOp::create(loc);
  OpBuilder b = OpBuilder::atBlockEnd(out->getBody());
  builder = &b;
  auto solver = smt::SolverOp::create(b, loc, TypeRange{}, ValueRange{});
  b.createBlock(&solver.getBodyRegion());
  SmallVector<Value> assumptions;

  // The inputs of the root, from the declared constants.
  SmallVector<SmallVector<Value>> arguments;
  for (const Port &port : inputs) {
    StringRef name = port.name;
    if (!name.consume_front("impdef:"))
      continue;
    arguments.push_back(declare(port.type, "impdef." + symbolPart(name)));
    assume(port.type, arguments.back(), port.range, assumptions);
  }
  llvm::StringMap<SmallVector<Value>> before, after;
  for (const StateField &field : iface->fields) {
    before[field.name] = declare(field.type, "s0." + field.name);
    assume(field.type, before[field.name], field.range, assumptions);
  }
  Value instruction;
  if (takesInstruction(root)) {
    instruction = declare(b.getIntegerType(iface->window), "enc0").front();
    if (std::optional<Encoding> encoding = encodingOf(root)) {
      auto fixed = [&](const APInt &mask, const APInt &value) -> Value {
        return smt::EqOp::create(
            b, loc, smt::BVAndOp::create(b, loc, instruction, constant(mask)),
            constant(value));
      };
      assumptions.push_back(fixed(encoding->mask, encoding->value));
      for (auto &[mask, value] : encoding->exclude)
        assumptions.push_back(smt::NotOp::create(b, loc, fixed(mask, value)));
    }
  }
  Value envBefore, envAfter;
  if (hasCuts)
    envBefore = smt::DeclareFunOp::create(b, loc, env, b.getStringAttr("e0"));
  for (const StateField &field : iface->fields)
    after[field.name] = declare(field.type, "s1." + field.name);
  if (hasCuts)
    envAfter = smt::DeclareFunOp::create(b, loc, env, b.getStringAttr("e1"));
  SmallVector<SmallVector<Value>> results;
  for (const Port &port : outputs) {
    StringRef name = port.name;
    if (name == "outcome")
      results.push_back(declare(port.type, "outcome1"));
    else if (name.consume_front("payload:"))
      results.push_back(declare(port.type, "payload1." + symbolPart(name)));
    else
      results.emplace_back();
  }

  IRMapping mapping;
  Block &body = root.getBody().front();
  unsigned next = 0, impdef = 0;
  for (const Port &port : inputs) {
    StringRef name = port.name;
    SmallVector<Value> values;
    if (name.consume_front("encoding[")) {
      unsigned high = 0, low = 0;
      auto [h, l] = name.drop_back().split(':');
      h.getAsInteger(10, high);
      l.getAsInteger(10, low);
      values.push_back(smt::ExtractOp::create(
          b, loc, smt::BitVectorType::get(b.getContext(), high - low + 1), low,
          instruction));
    } else if (name.starts_with("impdef:")) {
      values = arguments[impdef++];
    } else {
      const Place &place = iface->placeOf(name);
      values = before[place.field];
      Type fieldType = iface->field(place.field).type;
      if (place.index) {
        if (cast<hw::ArrayType>(fieldType).getNumElements() > 1) {
          Value index = constant(APInt(place.indexWidth, *place.index));
          for (Value &v : values)
            v = smt::ArraySelectOp::create(b, loc, v, index);
        }
      } else if (fieldType != port.type) {
        values = {resize(b, loc, values.front(),
                         port.type.getIntOrFloatBitWidth(), false)};
      }
    }
    for (Value v : values)
      mapping.map(body.getArgument(next++), v);
  }
  if (hasCuts)
    mapping.map(body.getArgument(next++), envBefore);
  for (Value assumption : assumptions)
    smt::AssertOp::create(b, loc, assumption);

  SmallVector<Value> conjuncts;
  auto equate = [&](ArrayRef<Value> lhs, ArrayRef<Value> rhs) {
    for (auto [l, r] : llvm::zip_equal(lhs, rhs))
      conjuncts.push_back(smt::EqOp::create(b, loc, l, r));
  };
  // Every occurrence of a cut declares its functions, and the scope declares
  // each once.
  llvm::StringMap<Value> functions;
  auto *ret = body.getTerminator();
  for (Operation &op : body.without_terminator()) {
    auto declaration = dyn_cast<smt::DeclareFunOp>(op);
    if (declaration && isa<smt::SMTFuncType>(declaration.getType())) {
      auto [it, inserted] =
          functions.insert({*declaration.getNamePrefix(), Value()});
      if (!inserted) {
        if (it->second.getType() != declaration.getType())
          return fail(op.getLoc(), "two cut functions are named " +
                                       *declaration.getNamePrefix());
        mapping.map(declaration.getResult(), it->second);
        continue;
      }
      it->second = b.clone(op, mapping)->getResult(0);
      continue;
    }
    b.clone(op, mapping);
  }
  unsigned position = 0;
  llvm::StringMap<SmallVector<Value>> written;
  for (auto [port, declared] : llvm::zip_equal(outputs, results)) {
    unsigned size = converter->sorts(port.type).size();
    SmallVector<Value> values;
    for (Value v : ret->getOperands().slice(position, size))
      values.push_back(mapping.lookupOrDefault(v));
    position += size;
    if (!StringRef(port.name).starts_with("global:")) {
      equate(declared, values);
      continue;
    }
    const Place &place = iface->placeOf(port.name);
    Type fieldType = iface->field(place.field).type;
    if (!place.index) {
      if (fieldType != port.type)
        values = {resize(b, loc, values.front(),
                         fieldType.getIntOrFloatBitWidth(), true)};
      written[place.field] = values;
      continue;
    }
    auto it = written.find(place.field);
    SmallVector<Value> arrays =
        it != written.end() ? it->second : before[place.field];
    if (cast<hw::ArrayType>(fieldType).getNumElements() == 1) {
      arrays = values;
    } else {
      Value index = constant(APInt(place.indexWidth, *place.index));
      for (auto [array, v] : llvm::zip_equal(arrays, values))
        array = smt::ArrayStoreOp::create(b, loc, array, index, v);
    }
    written[place.field] = arrays;
  }
  if (hasCuts)
    equate(envAfter, mapping.lookupOrDefault(ret->getOperands().back()));
  for (const StateField &field : iface->fields) {
    auto it = written.find(field.name);
    equate(after[field.name],
           it != written.end() ? it->second : before[field.name]);
  }
  if (conjuncts.size() == 1)
    smt::AssertOp::create(b, loc, conjuncts.front());
  else if (!conjuncts.empty())
    smt::AssertOp::create(b, loc, smt::AndOp::create(b, loc, conjuncts));
  smt::YieldOp::create(b, loc);

  emitHeader(root, solver, os);
  smt::SMTEmissionOptions emission;
  emission.inlineSingleUseValues = true;
  emission.emitReset = false;
  return smt::exportSMTLIB(*out, os, emission);
}

LogicalResult isakit::smtlib::emit(ModuleOp module, const EmitOptions &options,
                                   llvm::raw_ostream &os,
                                   llvm::raw_ostream &err) {
  module.getContext()
      ->loadDialect<arith::ArithDialect, hw::HWDialect, smt::SMTDialect,
                    ub::UBDialect>();
  return Emitter(module, options, err).run(os);
}
