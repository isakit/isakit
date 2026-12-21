//===- Emitter.cpp - SMT-LIB relations of the static IR -------------------===//
//
// The emitter converts the roots of a relation to functions over SMT sorts
// and inlines their bodies into a solver scope whose declared constants stand
// for the state, the environment, the outcome, and the payloads after each
// step, the instruction of each step, and the implementation choices. The
// relation of one root relates the outputs of the root to its inputs. The
// step relation selects the root of each step by its encoding, or in a
// program by the instruction at the PC, advances the PC past an instruction
// that retires without branching, and keeps the state after a step that does
// not retire. ExportSMTLIB prints the scope after a header with the logic and
// the labels of the enumerations.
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

/// The state, the environment, the outcome, and the payloads after a step or
/// a root. The environment is null when the relation has none, and the
/// outcome is null for a root without one.
struct StepValues {
  llvm::StringMap<SmallVector<Value>> fields;
  Value env;
  Value outcome;
  llvm::StringMap<SmallVector<Value>> payloads;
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

  /// The roots of the relation in the order of the module.
  SmallVector<func::FuncOp> roots;
  /// Whether the relation is that of one root rather than the step relation.
  bool single = false;
  /// The root that the step decodes for each instruction of the program, or
  /// an empty name for an instruction that no root decodes.
  SmallVector<std::string> decoded;
  bool hasEnv = false;
  Type envType;
  /// The inputs and outputs of each root, with the types before conversion.
  llvm::StringMap<std::pair<SmallVector<Port>, SmallVector<Port>>> ports;

  OpBuilder *builder = nullptr;
  Location loc = UnknownLoc::get(module.getContext());
  llvm::StringMap<SmallVector<Value>> impdefs;
  /// The functions of the cuts, declared once for the scope.
  llvm::StringMap<Value> functions;
  SmallVector<Value> assumptions;

  LogicalResult fail(Location at, const Twine &message);
  LogicalResult selectRoots();
  void collectEnums(Type type);
  void nameSymbols();
  SmallVector<Value> declare(Type type, const std::string &name);
  Value declareSort(Type sort, const std::string &name);
  Value constant(const APInt &value);
  Value constant(uint64_t value, unsigned width);
  void assumeLabels(Type type, ArrayRef<Value> &values,
                    SmallVectorImpl<Value> &assumptions);
  void assume(Type type, ArrayRef<Value> values,
              const std::optional<Bounds> &range,
              SmallVectorImpl<Value> &assumptions);
  void collectPorts(func::FuncOp root);
  ArrayRef<Port> inputsOf(func::FuncOp root) {
    return ports[root.getSymName()].first;
  }
  ArrayRef<Port> outputsOf(func::FuncOp root) {
    return ports[root.getSymName()].second;
  }
  Value outcomeConstant(StringRef label);
  SmallVector<Value> encodingConditions(Value instruction,
                                        const Encoding &encoding);
  Value matches(Value instruction, const Encoding &encoding);
  void declareImpdefs();
  void declareResults(StepValues &values, unsigned step);
  FailureOr<StepValues> applyRoot(func::FuncOp root, const StepValues &before,
                                  Value instruction, unsigned step);
  StepValues select(Value condition, const StepValues &a,
                    const StepValues &b);
  void advance(StepValues &after, const StepValues &before,
               const Advance &kind);
  void equate(const StepValues &declared, const StepValues &values);
  void emitHeader(Operation *solver, llvm::raw_ostream &os);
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

/// Finds the roots of the relation and removes the other functions. A program
/// keeps the roots that decode its instructions, and the step relation
/// without a program keeps the roots with an encoding.
LogicalResult Emitter::selectRoots() {
  SmallVector<func::FuncOp> funcs(module.getOps<func::FuncOp>());
  bool program = !options.instructions.empty();
  if (options.steps == 0)
    return fail(module.getLoc(), "the relation needs at least one step");
  if (!options.root.empty()) {
    if (options.steps != 1 || program || !options.symbols.empty())
      return fail(module.getLoc(), "a relation of one root has one step and "
                                   "no program, and --root selects one root");
    for (func::FuncOp func : funcs)
      if (func.getSymName() == options.root)
        roots.push_back(func);
    if (roots.empty())
      return fail(module.getLoc(), "the module has no root " + options.root);
    single = true;
  } else if (funcs.size() == 1 && options.steps == 1 && !program &&
             options.symbols.empty()) {
    roots.push_back(funcs.front());
    single = true;
  } else if (!options.symbols.empty() || program) {
    if (!program)
      return fail(module.getLoc(), "the program has no instructions");
    llvm::StringSet<> kept;
    for (const Instruction &inst : options.instructions) {
      func::FuncOp func = decodedRoot(funcs, inst.window);
      decoded.push_back(func ? func.getSymName().str() : "");
      if (func)
        kept.insert(func.getSymName());
    }
    for (func::FuncOp func : funcs)
      if (kept.contains(func.getSymName()))
        roots.push_back(func);
  } else {
    for (func::FuncOp func : funcs)
      if (encodingOf(func))
        roots.push_back(func);
    if (roots.empty())
      return fail(module.getLoc(), "no root of the module has an encoding");
  }
  for (func::FuncOp func : funcs)
    if (!llvm::is_contained(roots, func))
      func.erase();
  return success();
}

void Emitter::collectEnums(Type type) {
  if (auto enumType = dyn_cast<ISA::EnumType>(type)) {
    auto it = llvm::find_if(enums, [&](ISA::EnumType e) {
      return e.getName() == enumType.getName();
    });
    // The labels of Outcome come from the interface, and roots differ in the
    // labels they list.
    if (it == enums.end())
      enums.push_back(enumType);
    else if (*it != enumType && enumType.getName().getValue() != "Outcome")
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
    values.push_back(declareSort(sort, n));
  return values;
}

Value Emitter::declareSort(Type sort, const std::string &name) {
  return smt::DeclareFunOp::create(*builder, loc, sort,
                                   builder->getStringAttr(options.prefix + name));
}

Value Emitter::constant(const APInt &value) {
  return smt::BVConstantOp::create(*builder, loc, value);
}

Value Emitter::constant(uint64_t value, unsigned width) {
  return smt::BVConstantOp::create(*builder, loc, value, width);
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
          constant(size - 1, width)));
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
/// with one name and different types get a number appended, and the choices
/// of a root are numbered in walk order with the step 0, which the relation
/// renames for later steps.
void Emitter::nameSymbols() {
  std::map<std::string, std::string> cuts;
  llvm::StringSet<> used;
  for (func::FuncOp root : roots) {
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
        symbol = options.prefix + "cut." + it->second;
      } else if (isa<ISA::ArbitraryOp>(op)) {
        symbol = options.prefix + "arb0." + symbolPart(root.getSymName()) +
                 "." +
                 std::to_string(choices++);
      } else {
        return;
      }
      op->setAttr(symbolAttr, StringAttr::get(op->getContext(), symbol));
    });
  }
}

void Emitter::collectPorts(func::FuncOp root) {
  auto &[inputs, outputs] = ports[root.getSymName()];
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
}

Value Emitter::outcomeConstant(StringRef label) {
  unsigned width =
      std::max(1u, llvm::Log2_64_Ceil(iface->outcomes.size()));
  auto it = llvm::find(iface->outcomes, label);
  assert(it != iface->outcomes.end() && "not a label of Outcome");
  return constant(it - iface->outcomes.begin(), width);
}

/// Returns the conditions that an instruction matches an encoding and each
/// of its exclusions.
SmallVector<Value> Emitter::encodingConditions(Value instruction,
                                               const Encoding &encoding) {
  OpBuilder &b = *builder;
  auto fixed = [&](const APInt &mask, const APInt &value) -> Value {
    return smt::EqOp::create(
        b, loc, smt::BVAndOp::create(b, loc, instruction, constant(mask)),
        constant(value));
  };
  SmallVector<Value> conditions{fixed(encoding.mask, encoding.value)};
  for (auto &[mask, value] : encoding.exclude)
    conditions.push_back(smt::NotOp::create(b, loc, fixed(mask, value)));
  return conditions;
}

/// Returns whether an instruction matches an encoding and none of its
/// exclusions.
Value Emitter::matches(Value instruction, const Encoding &encoding) {
  SmallVector<Value> conjuncts = encodingConditions(instruction, encoding);
  if (conjuncts.size() == 1)
    return conjuncts.front();
  return smt::AndOp::create(*builder, loc, conjuncts);
}

/// Declares each implementation choice of the roots once, with the
/// assumptions of its range and labels.
void Emitter::declareImpdefs() {
  for (func::FuncOp root : roots)
    for (const Port &port : inputsOf(root)) {
      StringRef name = port.name;
      if (!name.consume_front("impdef:") || impdefs.contains(name))
        continue;
      impdefs[name] = declare(port.type, "impdef." + symbolPart(name));
      assume(port.type, impdefs[name], port.range, assumptions);
    }
}

/// Declares the outcome and the payloads after a step. The relation of one
/// root declares an outcome only when the root has one.
void Emitter::declareResults(StepValues &values, unsigned step) {
  std::string k = std::to_string(step);
  bool outcome = true;
  if (single)
    outcome = llvm::any_of(outputsOf(roots.front()),
                           [](const Port &p) { return p.name == "outcome"; });
  if (outcome)
    values.outcome = declareSort(
        smt::BitVectorType::get(
            module.getContext(),
            std::max(1u, llvm::Log2_64_Ceil(iface->outcomes.size()))),
        "outcome" + k);
  for (auto &[name, type] : iface->payloads)
    values.payloads[name] =
        declare(type, "payload" + k + "." + symbolPart(name));
}

/// Inlines the converted body of a root with its inputs bound to the values
/// before it and returns the values after it. The fields that the root does
/// not write keep their values, and a payload that the root does not produce
/// is the default value.
FailureOr<StepValues> Emitter::applyRoot(func::FuncOp root,
                                         const StepValues &before,
                                         Value instruction, unsigned step) {
  OpBuilder &b = *builder;
  ArrayRef<Port> inputs = inputsOf(root), outputs = outputsOf(root);
  IRMapping mapping;
  Block &body = root.getBody().front();
  unsigned next = 0;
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
    } else if (name.consume_front("impdef:")) {
      values = impdefs[name];
    } else {
      const Place &place = iface->placeOf(name);
      values = before.fields.lookup(place.field);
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
  bool hasCuts = next < body.getNumArguments();
  if (hasCuts)
    mapping.map(body.getArgument(next++), before.env);

  // Every occurrence of a cut declares its functions, and the scope declares
  // each once. The constants of the choices take the step in their names.
  std::string prefix = options.prefix + "arb" + std::to_string(step) + ".";
  std::string first = options.prefix + "arb0.";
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
    Operation *clone = b.clone(op, mapping);
    if (declaration && declaration.getNamePrefix())
      if (StringRef name = *declaration.getNamePrefix();
          name.consume_front(first))
        cast<smt::DeclareFunOp>(clone).setNamePrefixAttr(
            b.getStringAttr(prefix + name));
  }

  StepValues after;
  after.fields = before.fields;
  after.env = before.env;
  for (auto &[name, type] : iface->payloads)
    after.payloads[name] = converter->defaults(b, loc, type);
  unsigned position = 0;
  for (const Port &port : outputs) {
    unsigned size = converter->sorts(port.type).size();
    SmallVector<Value> values;
    for (Value v : ret->getOperands().slice(position, size))
      values.push_back(mapping.lookupOrDefault(v));
    position += size;
    StringRef name = port.name;
    if (name == "outcome") {
      after.outcome = values.front();
      continue;
    }
    if (name.consume_front("payload:")) {
      after.payloads[name] = values;
      continue;
    }
    const Place &place = iface->placeOf(port.name);
    Type fieldType = iface->field(place.field).type;
    if (!place.index) {
      if (fieldType != port.type)
        values = {resize(b, loc, values.front(),
                         fieldType.getIntOrFloatBitWidth(), true)};
      after.fields[place.field] = values;
      continue;
    }
    // The elements of an array that a root writes are stored in order into
    // the array before the root.
    SmallVector<Value> &arrays = after.fields[place.field];
    if (cast<hw::ArrayType>(fieldType).getNumElements() == 1) {
      arrays = values;
    } else {
      Value index = constant(APInt(place.indexWidth, *place.index));
      for (auto [array, v] : llvm::zip_equal(arrays, values))
        array = smt::ArrayStoreOp::create(b, loc, array, index, v);
    }
  }
  if (hasCuts)
    after.env = mapping.lookupOrDefault(ret->getOperands().back());
  return after;
}

/// Returns the values of `a` where a condition holds and of `b` elsewhere.
StepValues Emitter::select(Value condition, const StepValues &a,
                           const StepValues &b) {
  auto ite = [&](Value t, Value f) -> Value {
    if (t == f)
      return t;
    return smt::IteOp::create(*builder, loc, condition, t, f);
  };
  auto iteAll = [&](ArrayRef<Value> t, ArrayRef<Value> f) {
    SmallVector<Value> result;
    for (auto [x, y] : llvm::zip_equal(t, f))
      result.push_back(ite(x, y));
    return result;
  };
  StepValues result;
  for (const StateField &field : iface->fields)
    result.fields[field.name] =
        iteAll(a.fields.lookup(field.name), b.fields.lookup(field.name));
  if (a.env)
    result.env = ite(a.env, b.env);
  result.outcome = ite(a.outcome, b.outcome);
  for (auto &[name, type] : iface->payloads)
    result.payloads[name] =
        iteAll(a.payloads.lookup(name), b.payloads.lookup(name));
  return result;
}

/// Retires an instruction that executes as a NOP, which ends early with an
/// EndOfInstructionException whose reason is EndOfInstructionReason_Retired,
/// with the default payload. Then advances the PC past an instruction that
/// retires without branching, as stepAdvance of the Lean model does.
void Emitter::advance(StepValues &after, const StepValues &before,
                      const Advance &kind) {
  if (kind.kind != Advance::Kind::Plain && kind.kind != Advance::Kind::Marker)
    return;
  OpBuilder &b = *builder;
  auto payload = iface->payloads.find("EndOfInstructionException");
  auto structType = payload != iface->payloads.end()
                        ? dyn_cast<hw::StructType>(payload->second)
                        : hw::StructType();
  if (structType &&
      llvm::is_contained(iface->outcomes, "Exception_EndOfInstructionException")) {
    unsigned offset = 0;
    for (auto field : structType.getElements()) {
      auto reason = dyn_cast<ISA::EnumType>(field.type);
      std::optional<unsigned> label =
          reason ? converter->labelIndex(reason, "EndOfInstructionReason_Retired")
                 : std::nullopt;
      if (field.name.getValue() == "reason" && label) {
        Value nop = smt::AndOp::create(
            b, loc,
            smt::EqOp::create(
                b, loc, after.outcome,
                outcomeConstant("Exception_EndOfInstructionException")),
            smt::EqOp::create(
                b, loc,
                after.payloads.lookup("EndOfInstructionException")[offset],
                constant(*label, converter->enumWidth(reason))));
        after.outcome = smt::IteOp::create(
            b, loc, nop, outcomeConstant("Retired"), after.outcome);
        SmallVector<Value> &values =
            after.payloads["EndOfInstructionException"];
        for (auto [v, d] : llvm::zip_equal(
                 values, converter->defaults(b, loc, structType)))
          v = smt::IteOp::create(b, loc, nop, d, v);
        break;
      }
      offset += converter->sorts(field.type).size();
    }
  }
  Value pc = before.fields.lookup(kind.pc).front();
  Value next = smt::BVAddOp::create(
      b, loc, pc,
      constant(4, cast<smt::BitVectorType>(pc.getType()).getWidth()));
  Value retired =
      smt::EqOp::create(b, loc, after.outcome, outcomeConstant("Retired"));
  Value written = after.fields[kind.pc].front();
  Value advanced = smt::IteOp::create(b, loc, retired, next, written);
  if (kind.kind == Advance::Kind::Plain) {
    after.fields[kind.pc] = {advanced};
    return;
  }
  auto enumType = cast<ISA::EnumType>(iface->field("Branchtypetaken").type);
  Value marker =
      constant(*converter->labelIndex(enumType, "BranchType_UNKNOWN"),
               converter->enumWidth(enumType));
  Value branch = after.fields["Branchtypetaken"].front();
  Value straight = smt::EqOp::create(b, loc, branch, marker);
  after.fields[kind.pc] = {
      smt::IteOp::create(b, loc, straight, advanced, written)};
  after.fields["Branchtypetaken"] = {smt::IteOp::create(
      b, loc, straight, before.fields.lookup("Branchtypetaken").front(),
      branch)};
}

/// Asserts that the declared values after a step equal the values that the
/// relation gives them.
void Emitter::equate(const StepValues &declared, const StepValues &values) {
  OpBuilder &b = *builder;
  SmallVector<Value> conjuncts;
  auto equal = [&](ArrayRef<Value> lhs, ArrayRef<Value> rhs) {
    for (auto [l, r] : llvm::zip_equal(lhs, rhs))
      conjuncts.push_back(smt::EqOp::create(b, loc, l, r));
  };
  if (declared.outcome)
    equal(declared.outcome, values.outcome);
  for (auto &[name, type] : iface->payloads)
    equal(declared.payloads.lookup(name), values.payloads.lookup(name));
  if (declared.env)
    equal(declared.env, values.env);
  for (const StateField &field : iface->fields)
    equal(declared.fields.lookup(field.name), values.fields.lookup(field.name));
  if (conjuncts.size() == 1)
    smt::AssertOp::create(b, loc, conjuncts.front());
  else if (!conjuncts.empty())
    smt::AssertOp::create(b, loc, smt::AndOp::create(b, loc, conjuncts));
}

void Emitter::emitHeader(Operation *solver, llvm::raw_ostream &os) {
  bool arrays = false, functions = false;
  solver->walk([&](Operation *op) {
    for (Type type : op->getResultTypes()) {
      arrays |= isa<smt::ArrayType>(type);
      functions |= isa<smt::SMTFuncType, smt::SortType>(type);
    }
  });
  os << "; Generated by " << isakit::getVersion() << "\n";
  if (single) {
    os << "; isakit model of " << roots.front().getSymName() << "\n";
    if (roots.front()->hasAttr("isa.fixed"))
      os << "; This model takes zero for an ARBITRARY integer without a "
            "range, so it\n; holds for that choice only.\n";
  } else {
    os << "; isakit model of " << roots.size()
       << (roots.size() == 1 ? " root" : " roots") << " over "
       << options.steps << (options.steps == 1 ? " step" : " steps") << "\n";
    SmallVector<StringRef> fixed;
    for (func::FuncOp root : roots)
      if (root->hasAttr("isa.fixed"))
        fixed.push_back(root.getSymName());
    if (!fixed.empty())
      os << "; This model takes zero for an ARBITRARY integer without a "
            "range in\n; " << llvm::join(fixed, ", ")
         << ", so it holds for that choice only.\n";
  }
  // A relation with a prefix sets no logic, so that it can be concatenated
  // with others.
  if (options.prefix.empty())
    os << "(set-logic QF_" << (arrays ? "A" : "") << (functions ? "UF" : "")
       << "BV)\n";
  for (ISA::EnumType type : enums) {
    unsigned width = converter->enumWidth(type);
    for (auto [i, label] : llvm::enumerate(converter->labels(type))) {
      SmallString<32> bits;
      APInt(width, i).toStringUnsigned(bits, 2);
      os << "(define-fun " << options.prefix
         << symbolPart(type.getName().getValue()) << "."
         << symbolPart(label) << " () (_ BitVec " << width << ") #b"
         << std::string(width - bits.size(), '0') << bits << ")\n";
    }
  }
}

LogicalResult Emitter::run(llvm::raw_ostream &os) {
  // The prefix keeps every symbol a simple symbol of SMT-LIB that does not
  // start with a digit.
  StringRef prefix = options.prefix;
  if (!prefix.empty() &&
      (llvm::isDigit(prefix.front()) ||
       !llvm::all_of(prefix, [](char c) {
         return llvm::isAlnum(c) || StringRef("~!@$%^&*_-+=<>.?/").contains(c);
       })))
    return fail(module.getLoc(), "the prefix " + prefix +
                                     " is not the start of a simple symbol");
  if (failed(selectRoots()))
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

  for (func::FuncOp root : roots)
    if (takesArguments(root))
      return fail(root.getLoc(), "the SMT-LIB backend does not support the "
                                 "root " +
                                     root.getSymName() +
                                     ", which takes arguments");
  for (func::FuncOp root : roots)
    collectPorts(root);
  SmallVector<std::string> fallbacks;
  bool program = !options.instructions.empty();
  Advance advanceKind;
  if (!single) {
    for (func::FuncOp root : roots)
      if (!llvm::any_of(outputsOf(root), [](const Port &port) {
            return port.name == "outcome";
          }))
        return fail(root.getLoc(), "the root " + root.getSymName() +
                                       " has no outcome, which a step "
                                       "relation needs");
    advanceKind = advanceOf(module, *iface);
    if (program && advanceKind.kind == Advance::Kind::None)
      return fail(module.getLoc(),
                  "a program needs a step that advances the PC" +
                      (advanceKind.reason.empty()
                           ? Twine()
                           : ", which this model does not have since " +
                                 advanceKind.reason));
    if (program && !iface->field(advanceKind.pc).type.isInteger(64))
      return fail(module.getLoc(), "a program needs a PC of 64 bits");
    if (!program && !advanceKind.reason.empty())
      err << "smt warning: the steps do not advance the PC, since "
          << advanceKind.reason << "\n";
    for (const Instruction &inst : options.instructions)
      if (inst.window.getBitWidth() != iface->window)
        return fail(module.getLoc(),
                    "the instructions of the program need an instruction "
                    "window of " +
                        Twine(inst.window.getBitWidth()) + " bits");
  }

  for (func::FuncOp root : roots) {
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
  }
  for (const StateField &field : iface->fields)
    collectEnums(field.type);
  if (hadError)
    return failure();
  // The label definitions start with those of Outcome.
  for (ISA::EnumType &type : enums)
    if (type.getName().getValue() == "Outcome")
      std::swap(type, enums.front());

  nameSymbols();
  // A root without cuts leaves the environment unchanged and takes none, and
  // a relation without cuts has none.
  if (options.flatMemory) {
    auto bv = [&](unsigned width) {
      return smt::BitVectorType::get(module.getContext(), width);
    };
    envType = smt::ArrayType::get(module.getContext(), bv(64), bv(8));
  } else {
    envType =
        smt::SortType::get(module.getContext(), options.prefix + "Env");
  }
  for (func::FuncOp root : roots) {
    bool hasCuts =
        root.walk([](ISA::CutOp) { return WalkResult::interrupt(); })
            .wasInterrupted();
    hasEnv |= hasCuts;
    if (hasCuts)
      threadEnvironment(root, envType);
    flattenControlFlow(root);
    if (failed(
            convertFunction(root, *converter, options.flatMemory, fallbacks)))
      return fail(root.getLoc(),
                  "cannot convert " + root.getSymName() + " to SMT sorts");
  }
  llvm::sort(fallbacks);
  fallbacks.erase(llvm::unique(fallbacks), fallbacks.end());
  for (const std::string &callee : fallbacks)
    err << "smt warning: the cut " << callee
        << " has a signature of no known memory access, so it leaves the "
           "flat memory unchanged\n";

  OwningOpRef<ModuleOp> out = ModuleOp::create(loc);
  OpBuilder b = OpBuilder::atBlockEnd(out->getBody());
  builder = &b;
  auto solver = smt::SolverOp::create(b, loc, TypeRange{}, ValueRange{});
  b.createBlock(&solver.getBodyRegion());

  declareImpdefs();
  StepValues state;
  for (const StateField &field : iface->fields) {
    state.fields[field.name] = declare(field.type, "s0." + field.name);
    assume(field.type, state.fields[field.name], field.range, assumptions);
  }
  Value base;
  if (program)
    base = declareSort(smt::BitVectorType::get(b.getContext(), 64),
                       "program.base");
  Type window = smt::BitVectorType::get(b.getContext(), iface->window);
  for (unsigned step = 1; step <= options.steps; ++step) {
    std::string k = std::to_string(step);
    Value instruction;
    if (!single || takesInstruction(roots.front()))
      instruction = declareSort(window, "enc" + std::to_string(step - 1));
    if (step == 1 && hasEnv)
      state.env = declareSort(envType, "e0");
    StepValues declared;
    for (const StateField &field : iface->fields)
      declared.fields[field.name] = declare(field.type, "s" + k + "." +
                                                            field.name);
    if (hasEnv)
      declared.env = declareSort(envType, "e" + k);
    declareResults(declared, step);

    if (step == 1) {
      if (single && instruction)
        if (std::optional<Encoding> encoding = encodingOf(roots.front()))
          assumptions.append(encodingConditions(instruction, *encoding));
      for (Value assumption : assumptions)
        smt::AssertOp::create(b, loc, assumption);
    }

    if (single) {
      FailureOr<StepValues> values =
          applyRoot(roots.front(), state, instruction, 0);
      if (failed(values))
        return failure();
      equate(declared, *values);
      break;
    }

    // The input of the roots, where a step that tells branches apart by
    // Branchtypetaken sets it to the label of no branch.
    StepValues input = state;
    if (advanceKind.kind == Advance::Kind::Marker) {
      auto enumType =
          cast<ISA::EnumType>(iface->field("Branchtypetaken").type);
      input.fields["Branchtypetaken"] = {
          constant(*converter->labelIndex(enumType, "BranchType_UNKNOWN"),
                   converter->enumWidth(enumType))};
    }
    StepValues undecoded = state;
    undecoded.outcome = outcomeConstant("Undecoded");
    for (auto &[name, type] : iface->payloads)
      undecoded.payloads[name] = converter->defaults(b, loc, type);

    StepValues result = undecoded;
    if (program) {
      Value offset = smt::BVAddOp::create(
          b, loc, state.fields.lookup(advanceKind.pc).front(),
          smt::BVNegOp::create(b, loc, base));
      SmallVector<Value> at;
      Value fetched = constant(APInt(iface->window, 0));
      for (const Instruction &inst : options.instructions)
        at.push_back(smt::EqOp::create(b, loc, offset,
                                       constant(inst.offset, 64)));
      for (size_t i = at.size(); i-- > 0;)
        fetched = smt::IteOp::create(
            b, loc, at[i], constant(options.instructions[i].window), fetched);
      smt::AssertOp::create(b, loc,
                            smt::EqOp::create(b, loc, instruction, fetched));
      for (func::FuncOp root : llvm::reverse(roots)) {
        SmallVector<Value> offsets;
        for (auto [name, here] : llvm::zip_equal(decoded, at))
          if (name == root.getSymName())
            offsets.push_back(here);
        Value condition = offsets.size() == 1
                              ? offsets.front()
                              : smt::OrOp::create(b, loc, offsets);
        FailureOr<StepValues> values =
            applyRoot(root, input, instruction, step - 1);
        if (failed(values))
          return failure();
        result = select(condition, *values, result);
      }
    } else {
      for (func::FuncOp root : llvm::reverse(roots)) {
        FailureOr<StepValues> values =
            applyRoot(root, input, instruction, step - 1);
        if (failed(values))
          return failure();
        result =
            select(matches(instruction, *encodingOf(root)), *values, result);
      }
    }
    advance(result, state, advanceKind);
    // A model without the outcome Retired holds after the first step.
    if (step > 1) {
      if (llvm::is_contained(iface->outcomes, "Retired"))
        result = select(smt::EqOp::create(b, loc, state.outcome,
                                          outcomeConstant("Retired")),
                        result, state);
      else
        result = state;
    }
    equate(declared, result);
    state = std::move(declared);
  }
  smt::YieldOp::create(b, loc);

  emitHeader(solver, os);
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
