//===- Emitter.cpp - Lean models of the static IR -------------------------===//
//
// The emitter writes one Lean file for a module of residual functions after
// preparation. The processor state becomes a structure with a field for
// every global the roots read or write, the cuts, choices, and
// implementation choices become methods of the class Env over an
// environment, and each root becomes a definition with one `let` for each
// operation. The checks run the residual functions with the interpreter and
// compare a `#guard` of the model with their results.
//
//===----------------------------------------------------------------------===//

#include "isakit/Lean/Emitter.h"
#include "isakit/Dialect/AP/Arith.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Model/Model.h"
#include "isakit/Specialize/Evaluator.h"
#include "isakit/Support/Version.h"

#include "circt/Dialect/Comb/CombOps.h"
#include "circt/Dialect/HW/HWOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Support/Format.h"

#include <random>

using namespace mlir;
using namespace isakit::spec;
using namespace isakit::model;
namespace ISA = isakit::isa;
namespace comb = circt::comb;
namespace hw = circt::hw;
using isakit::lean::EmitOptions;
using isakit::lean::Instruction;
using isakit::model::Relocation;
using llvm::APInt;

namespace {

bool isKeyword(StringRef s) {
  static const llvm::StringSet<> keywords = {"at",
                                             "by",
                                             "do",
                                             "else",
                                             "end",
                                             "fun",
                                             "have",
                                             "if",
                                             "in",
                                             "let",
                                             "match",
                                             "then",
                                             "with",
                                             "where",
                                             "from",
                                             "show",
                                             "open",
                                             "def",
                                             "theorem",
                                             "import",
                                             "structure",
                                             "class",
                                             "inductive",
                                             "instance",
                                             "deriving",
                                             "namespace",
                                             "section",
                                             "variable",
                                             "universe",
                                             "mutual",
                                             "return",
                                             "for",
                                             "unless",
                                             "try",
                                             "catch",
                                             "finally",
                                             "break",
                                             "continue",
                                             "macro",
                                             "syntax",
                                             "local",
                                             "private",
                                             "protected",
                                             "noncomputable",
                                             "partial",
                                             "unsafe",
                                             "abbrev",
                                             "example",
                                             "axiom",
                                             "calc",
                                             "Type",
                                             "Prop",
                                             "Sort",
                                             "forall",
                                             "exists",
                                             "this",
                                             "nomatch",
                                             "nofun",
                                             "suffices",
                                             "obtain",
                                             "termination_by",
                                             "decreasing_by"};
  return keywords.contains(s);
}

/// Returns a Lean identifier for a name.
std::string identifier(StringRef name) {
  std::string result;
  for (char c : name)
    result += (llvm::isAlnum(c) || c == '_') ? c : '_';
  if (result.empty() || llvm::isDigit(result[0]))
    result = "f" + result;
  if (isKeyword(result))
    return "«" + result + "»";
  return result;
}

/// Returns a Lean name for a dotted name, with an identifier for each part.
std::string qualifiedIdentifier(StringRef name) {
  SmallVector<StringRef> parts;
  name.split(parts, '.');
  std::string result;
  for (StringRef part : parts)
    result += (result.empty() ? "" : ".") + identifier(part);
  return result;
}

/// Returns a Lean string literal.
std::string stringLiteral(StringRef text) {
  std::string result = "\"";
  for (char c : text) {
    if (c == '"' || c == '\\')
      result += '\\';
    result += c;
  }
  return result + "\"";
}

std::string natLiteral(const APInt &v) {
  return llvm::toString(v, 10, /*Signed=*/false);
}

/// Returns a bitvector literal, or a boolean for one bit.
std::string literal(const APInt &v) {
  unsigned width = v.getBitWidth();
  if (width == 1)
    return v.getBoolValue() ? "true" : "false";
  if (v.ult(256))
    return natLiteral(v) + "#" + std::to_string(width);
  return "0x" + llvm::toString(v, 16, /*Signed=*/false) + "#" +
         std::to_string(width);
}

/// Returns the name of the generated structure of a nested part of the state
/// from its access path, without the quotes of keywords.
std::string structureName(StringRef access) {
  std::string name = "S_";
  for (char c : access)
    if (c == '.')
      name += '_';
    else if (llvm::isAlnum(c) || c == '_')
      name += c;
  return name;
}

/// Returns the literal of the index of an element of an array field.
std::string indexLiteral(const Place &place) {
  return "(" + std::to_string(*place.index) + "#" +
         std::to_string(place.indexWidth) + ")";
}

/// A method of the class Env.
struct Method {
  enum class Kind {
    Cut,
    /// A choice of a bitvector of any width.
    Bits,
    /// A choice of a boolean or a label.
    Choice,
    Impdef
  };
  Kind kind;
  std::string name;
  /// The callee of a cut, and whether the cut is a setter.
  std::string callee;
  bool setter = false;
  SmallVector<Type> operands;
  /// The names of the operands in the specification, empty when unknown.
  SmallVector<std::string> operandNames;
  SmallVector<Type> results;
  /// The implementation choice of an impdef method.
  std::string choice;
};

class Emitter {
public:
  Emitter(ModuleOp module, const EmitOptions &options, llvm::raw_ostream &err)
      : module(module), options(options), err(err) {}

  LogicalResult run(ModuleOp original, llvm::raw_ostream &os);
  LogicalResult runState(llvm::raw_ostream &os);

private:
  ModuleOp module;
  const EmitOptions &options;
  llvm::raw_ostream &err;
  bool hadError = false;

  SmallVector<ISA::EnumType> enums;
  llvm::StringMap<ISA::EnumType> enumsByName;
  /// The enumerations of the declared state.
  llvm::DenseSet<Type> stateEnums;
  SmallVector<hw::StructType> structs;
  DenseMap<Type, std::string> structNames;
  std::optional<Interface> iface;
  std::vector<Method> methods;
  std::map<std::string, size_t> methodsByKey;

  /// The tail of a block that a definition of its own computes.
  struct Part {
    std::string name;
    Block *block;
    Block::iterator start;
    SmallVector<Value> parameters;
    std::string type;
    bool env;
    func::FuncOp func;
  };

  // The function being emitted.
  DenseMap<Value, std::string> names;
  unsigned counter = 0;
  std::string out;
  func::FuncOp current;
  std::string signature;
  std::string arguments;
  std::vector<Part> parts;
  /// The names that `let`s of the function being emitted bind.
  llvm::StringSet<> bound;
  /// The number of operations emitted in the definition being emitted.
  unsigned emitted = 0;
  DenseMap<Operation *, unsigned> weights;

  bool fail(Location loc, const Twine &message);
  void registerType(Type type);
  std::string typeName(Type type);
  LogicalResult collect();
  std::string methodFor(Operation *op);
  std::string addMethod(Method method, StringRef key);
  std::string rootName(func::FuncOp func);
  /// Returns the type of the instruction window that the roots take.
  std::string windowType() const {
    return "BitVec " + std::to_string(iface->window);
  }
  std::string pcField() const;

  void line(unsigned indent, const Twine &text);
  std::string fresh() {
    std::string name = "x" + std::to_string(counter++);
    bound.insert(name);
    return name;
  }
  std::string operand(Value v);
  bool usesEnv(Operation *op);
  bool emitFunction(func::FuncOp func);
  bool emitBlock(Block &block, unsigned indent, bool env, func::FuncOp func,
                 std::optional<Block::iterator> from = std::nullopt);
  unsigned weight(Operation &op);
  bool outline(Block &block, Block::iterator start, unsigned indent, bool env,
               func::FuncOp func);
  bool emitOp(Operation &op, unsigned indent);
  bool emitRegionOp(Operation &op, unsigned indent);
  bool emitReturn(func::ReturnOp op, unsigned indent, func::FuncOp func);
  std::optional<std::string> expression(Operation &op);
  std::string aggregate(Attribute attr, Type type);

  void emitEnum(ISA::EnumType enumType, llvm::raw_ostream &os);
  void emitDeclarations(llvm::raw_ostream &os);
  void emitState(llvm::raw_ostream &os);
  void emitDecoder(ArrayRef<func::FuncOp> roots, const std::string &name,
                   llvm::raw_ostream &os);
  void emitStep(llvm::raw_ostream &os);
  bool emitStepAdvance(llvm::raw_ostream &os);
  void emitRegisters(llvm::raw_ostream &os);
  bool emitMemoryEnv(llvm::raw_ostream &os);
  bool emitLink(llvm::raw_ostream &os);
  bool emitProgram(bool memory, llvm::raw_ostream &os);
  bool emitTests(ModuleOp original, llvm::raw_ostream &os);
  std::string valueLiteral(const RuntimeValue &v, Type type);
  void encodeValue(const RuntimeValue &v, Type type,
                   SmallVectorImpl<std::string> &numbers);
};

} // namespace

bool Emitter::fail(Location loc, const Twine &message) {
  if (!hadError) {
    loc->walk([&](Location l) {
      if (auto file = dyn_cast<FileLineColLoc>(l)) {
        err << file.getFilename().getValue() << ":" << file.getLine() << ":"
            << file.getColumn() << ": ";
        return WalkResult::interrupt();
      }
      return WalkResult::advance();
    });
    err << "lean error: " << message << "\n";
  }
  hadError = true;
  return false;
}

//===----------------------------------------------------------------------===//
// Types and names
//===----------------------------------------------------------------------===//

void Emitter::registerType(Type type) {
  if (auto enumType = llvm::dyn_cast<ISA::EnumType>(type)) {
    if (enumType.getName().getValue() == "Outcome")
      return;
    auto it = enumsByName.find(enumType.getName().getValue());
    if (it == enumsByName.end()) {
      enumsByName[enumType.getName().getValue()] = enumType;
      enums.push_back(enumType);
    } else if (it->second != enumType) {
      fail(module.getLoc(),
           "two enumerations are named " + enumType.getName().getValue());
    }
    return;
  }
  if (auto array = llvm::dyn_cast<hw::ArrayType>(type)) {
    registerType(array.getElementType());
    return;
  }
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    if (structNames.count(type))
      return;
    for (auto field : structType.getElements())
      registerType(field.type);
    structNames[type] = "S" + std::to_string(structs.size());
    structs.push_back(structType);
  }
}

std::string Emitter::typeName(Type type) {
  if (auto integer = llvm::dyn_cast<IntegerType>(type))
    return integer.getWidth() == 1
               ? "Bool"
               : "BitVec " + std::to_string(integer.getWidth());
  if (llvm::isa<IndexType>(type))
    return "Nat";
  if (auto enumType = llvm::dyn_cast<ISA::EnumType>(type))
    return enumType.getName().getValue() == "Outcome"
               ? "Outcome"
               : identifier(enumType.getName().getValue());
  if (auto array = llvm::dyn_cast<hw::ArrayType>(type))
    return "(BitVec " + std::to_string(indexWidth(array.getNumElements())) +
           " → " + typeName(array.getElementType()) + ")";
  auto it = structNames.find(type);
  if (it != structNames.end())
    return it->second;
  fail(module.getLoc(), "unsupported type in a residual function");
  return "Unit";
}

LogicalResult Emitter::collect() {
  if (auto state = module->getAttrOfType<ArrayAttr>("isa.state")) {
    for (Attribute entry : state)
      if (auto dict = dyn_cast<DictionaryAttr>(entry))
        if (auto type = dict.getAs<TypeAttr>("type"))
          registerType(type.getValue());
    stateEnums.insert_range(enums);
  } else if (!options.state.empty()) {
    fail(module.getLoc(), "a model whose state is in another module needs a "
                          "configuration that declares the state");
  }
  for (auto func : module.getOps<func::FuncOp>()) {
    func.walk([&](Operation *op) {
      for (Type t : op->getResultTypes())
        registerType(t);
      for (Region &region : op->getRegions())
        for (Block &block : region)
          for (Type t : block.getArgumentTypes())
            registerType(t);
    });
    for (Type t : func.getArgumentTypes())
      registerType(t);
    for (Type t : func.getResultTypes())
      registerType(t);
  }
  if (hadError)
    return failure();
  // Valid is a declaration of State and mk the constructor of every
  // structure.
  Naming naming{identifier, [](StringRef access, StringRef name) {
                  return name == "mk" || (access.empty() && name == "Valid");
                }};
  FailureOr<Interface> collected =
      Interface::get(module, naming, [&](Location loc, const Twine &message) {
        fail(loc, message);
      });
  if (failed(collected))
    return failure();
  iface = std::move(*collected);
  // A root may not take the name of a generated declaration.
  llvm::StringSet<> reserved = {
      "step",       "State",       "Env",        "Result",    "Outcome",
      "Isakit",     "stepAdvance", "BitVec",     "Bool",      "Nat",
      "Int",        "List",        "Array",      "String",    "Prod",
      "Inhabited",  "Decidable",   "Checks",     "memoryEnv", "program",
      "fetch",      "stepi",       "run",        "run_add",   "run_mono",
      "stepi_exit", "run_exit",    "code",       "code_run",  "code_none",
      "fetch_none", "registers",   "delabState", "Symbols",   "Linked",
      "link"};
  for (ISA::EnumType enumType : enums)
    reserved.insert(typeName(enumType));
  for (hw::StructType structType : structs)
    reserved.insert(structNames[structType]);
  for (const std::string &interior : iface->interiors)
    reserved.insert(structureName(interior));
  for (func::FuncOp func : iface->roots)
    if (!reserved.insert(identifier(func.getSymName())).second)
      return fail(func.getLoc(), "the root " + func.getSymName() +
                                     " has the name of a generated "
                                     "declaration or of another root"),
             failure();
  return failure(hadError);
}

/// Returns the name of a root, qualified so that local names do not hide it.
std::string Emitter::rootName(func::FuncOp func) {
  return qualifiedIdentifier(options.ns) + "." + identifier(func.getSymName());
}

//===----------------------------------------------------------------------===//
// Methods
//===----------------------------------------------------------------------===//

std::string Emitter::methodFor(Operation *op) {
  std::string name, callee;
  bool setter = false;
  SmallVector<Type> operands, results;
  SmallVector<std::string> operandNames;
  Method::Kind kind = Method::Kind::Cut;
  if (auto cut = dyn_cast<ISA::CutOp>(op)) {
    name = cutName(cut);
    callee = cut.getCallee().str();
    setter = cut.getSetter();
    operands.append(cut.getArgs().getTypes().begin(),
                    cut.getArgs().getTypes().end());
    if (auto names = cut->getAttrOfType<ArrayAttr>("isa.names"))
      for (Attribute n : names)
        operandNames.push_back(llvm::cast<StringAttr>(n).getValue().str());
    results.append(cut.getResultTypes().begin(), cut.getResultTypes().end());
  } else {
    auto arbitrary = cast<ISA::ArbitraryOp>(op);
    Type type = arbitrary.getType();
    kind = Method::Kind::Choice;
    if (type.isInteger(1)) {
      name = "arbitrary_Bool";
    } else if (auto enumType = llvm::dyn_cast<ISA::EnumType>(type)) {
      name = "arbitrary_" + enumType.getName().getValue().str();
    } else {
      name = "arbitrary";
      kind = Method::Kind::Bits;
    }
    if (kind == Method::Kind::Choice)
      results.push_back(type);
  }
  std::string key = std::to_string(static_cast<int>(kind)) + " " + name;
  llvm::raw_string_ostream os(key);
  for (Type t : operands)
    os << " " << t;
  os << " ->";
  for (Type t : results)
    os << " " << t;
  return addMethod(
      {kind, name, callee, setter, operands, operandNames, results, ""}, key);
}

/// Returns the name of the method for a key, adding the method with a name
/// unique among the methods when the key is new.
std::string Emitter::addMethod(Method method, StringRef key) {
  auto it = methodsByKey.find(key.str());
  if (it != methodsByKey.end())
    return methods[it->second].name;
  std::string unique = identifier(method.name);
  for (unsigned k = 1;
       llvm::any_of(methods, [&](const Method &m) { return m.name == unique; });
       ++k)
    unique = identifier(method.name + "_" + std::to_string(k));
  method.name = unique;
  methodsByKey[key.str()] = methods.size();
  methods.push_back(std::move(method));
  return unique;
}

//===----------------------------------------------------------------------===//
// Functions
//===----------------------------------------------------------------------===//

void Emitter::line(unsigned indent, const Twine &text) {
  out += std::string(indent, ' ');
  out += text.str();
  out += "\n";
}

std::string Emitter::operand(Value v) {
  auto it = names.find(v);
  if (it == names.end()) {
    fail(v.getLoc(), "value used before it is emitted");
    return "sorry";
  }
  return it->second;
}

bool Emitter::usesEnv(Operation *op) {
  bool uses = false;
  op->walk([&](Operation *inner) {
    if (isa<ISA::CutOp, ISA::ArbitraryOp>(inner))
      uses = true;
  });
  return uses;
}

std::string Emitter::aggregate(Attribute attr, Type type) {
  if (auto integer = llvm::dyn_cast<IntegerAttr>(attr))
    return "(" + literal(integer.getValue()) + ")";
  if (auto label = llvm::dyn_cast<StringAttr>(attr))
    return typeName(type) + "." + identifier(label.getValue());
  auto elements = llvm::cast<ArrayAttr>(attr);
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    std::string text = "(" + typeName(type) + ".mk";
    for (auto [e, field] : llvm::zip(elements, structType.getElements()))
      text += " " + aggregate(e, field.type);
    return text + ")";
  }
  auto array = llvm::cast<hw::ArrayType>(type);
  std::string text = "(Isakit.ofList [";
  bool first = true;
  for (Attribute e : llvm::reverse(elements)) {
    if (!first)
      text += ", ";
    first = false;
    text += aggregate(e, array.getElementType());
  }
  return text + "])";
}

/// Returns the expression of an operation with one result.
std::optional<std::string> Emitter::expression(Operation &op) {
  auto x = [&](unsigned i) { return operand(op.getOperand(i)); };
  auto isBool = [](Value v) { return v.getType().isInteger(1); };
  auto asBits = [&](Value v) {
    return isBool(v) ? "(BitVec.ofBool " + operand(v) + ")" : operand(v);
  };
  auto variadic = [&](StringRef bitsOp, StringRef boolOp) -> std::string {
    bool b = isBool(op.getResult(0));
    std::string text;
    for (auto [i, v] : llvm::enumerate(op.getOperands())) {
      if (i)
        text += " " + (b ? boolOp : bitsOp).str() + " ";
      text += operand(v);
    }
    return text;
  };
  // Operations on one-bit values that Bool lacks go through BitVec 1.
  auto viaBits = [&](StringRef expr) {
    return "(" + expr.str() + ").getLsbD 0";
  };

  if (isa<comb::AddOp>(op) && !isBool(op.getResult(0))) {
    // The kernel evaluates a sum with a literal in as many steps as the value
    // of the literal, so a literal with its top bit set is subtracted.
    std::string text = x(0);
    for (Value v : op.getOperands().drop_front()) {
      auto constant = v.getDefiningOp<hw::ConstantOp>();
      if (constant && constant.getValue().isNegative())
        text += " - (" + literal(-constant.getValue()) + ")";
      else
        text += " + " + operand(v);
    }
    return text;
  }
  if (isa<comb::AddOp, comb::XorOp>(op))
    return variadic("^^^", "^^");
  if (isa<comb::MulOp, comb::AndOp>(op))
    return variadic(isa<comb::MulOp>(op) ? "*" : "&&&", "&&");
  if (isa<comb::OrOp>(op))
    return variadic("|||", "||");
  if (isa<comb::SubOp>(op))
    return isBool(op.getResult(0)) ? x(0) + " ^^ " + x(1) : x(0) + " - " + x(1);
  if (isa<comb::ShlOp, comb::ShrUOp, comb::ShrSOp, comb::DivUOp, comb::ModUOp,
          comb::DivSOp, comb::ModSOp>(op)) {
    std::string a = asBits(op.getOperand(0)), b = asBits(op.getOperand(1));
    std::string e;
    if (isa<comb::ShlOp>(op))
      e = a + " <<< " + b;
    else if (isa<comb::ShrUOp>(op))
      e = a + " >>> " + b;
    else if (isa<comb::ShrSOp>(op))
      e = a + ".sshiftRight' " + b;
    else if (isa<comb::DivUOp>(op))
      e = a + " / " + b;
    else if (isa<comb::ModUOp>(op))
      e = a + " % " + b;
    else if (isa<comb::DivSOp>(op))
      e = a + ".sdiv " + b;
    else
      e = a + ".srem " + b;
    return isBool(op.getResult(0)) ? viaBits(e) : e;
  }
  if (auto cmp = dyn_cast<comb::ICmpOp>(op)) {
    std::string a = x(0), b = x(1);
    using P = comb::ICmpPredicate;
    switch (cmp.getPredicate()) {
    case P::eq:
    case P::ceq:
    case P::weq:
      return a + " == " + b;
    case P::ne:
    case P::cne:
    case P::wne:
      return a + " != " + b;
    default:
      break;
    }
    a = asBits(op.getOperand(0));
    b = asBits(op.getOperand(1));
    switch (cmp.getPredicate()) {
    case P::ult:
      return a + ".ult " + b;
    case P::ule:
      return a + ".ule " + b;
    case P::ugt:
      return b + ".ult " + a;
    case P::uge:
      return b + ".ule " + a;
    case P::slt:
      return a + ".slt " + b;
    case P::sle:
      return a + ".sle " + b;
    case P::sgt:
      return b + ".slt " + a;
    case P::sge:
      return b + ".sle " + a;
    default:
      return std::nullopt;
    }
  }
  if (auto extract = dyn_cast<comb::ExtractOp>(op)) {
    unsigned width = extract.getType().getIntOrFloatBitWidth();
    std::string input = asBits(extract.getInput());
    if (width == 1)
      return input + ".getLsbD " + std::to_string(extract.getLowBit());
    return input + ".extractLsb' " + std::to_string(extract.getLowBit()) + " " +
           std::to_string(width);
  }
  if (auto concat = dyn_cast<comb::ConcatOp>(op)) {
    std::string text;
    for (auto [i, v] : llvm::enumerate(concat.getInputs())) {
      if (i)
        text += " ++ ";
      text += asBits(v);
    }
    return text;
  }
  if (auto replicate = dyn_cast<comb::ReplicateOp>(op))
    return "BitVec.replicate " + std::to_string(replicate.getMultiple()) + " " +
           asBits(replicate.getInput());
  if (auto clmul = dyn_cast<ISA::ClmulOp>(op))
    return "Isakit.clmul " +
           std::to_string(clmul.getType().getIntOrFloatBitWidth()) + " " +
           asBits(clmul.getLhs()) + " " + asBits(clmul.getRhs());
  if (isa<comb::MuxOp, arith::SelectOp>(op))
    return "if " + x(0) + " then " + x(1) + " else " + x(2);
  if (isa<arith::AndIOp, arith::OrIOp, arith::XOrIOp>(op)) {
    bool b = isBool(op.getResult(0));
    StringRef sym = isa<arith::AndIOp>(op)  ? (b ? "&&" : "&&&")
                    : isa<arith::OrIOp>(op) ? (b ? "||" : "|||")
                                            : (b ? "^^" : "^^^");
    return x(0) + " " + sym.str() + " " + x(1);
  }
  if (auto cmp = dyn_cast<arith::CmpIOp>(op)) {
    std::string a = x(0), b = x(1);
    using P = arith::CmpIPredicate;
    if (cmp.getPredicate() == P::eq)
      return a + " == " + b;
    if (cmp.getPredicate() == P::ne)
      return a + " != " + b;
    if (llvm::isa<IndexType>(cmp.getLhs().getType())) {
      switch (cmp.getPredicate()) {
      case P::ult:
        return "Decidable.decide (" + a + " < " + b + ")";
      case P::ule:
        return "Decidable.decide (" + a + " ≤ " + b + ")";
      case P::ugt:
        return "Decidable.decide (" + b + " < " + a + ")";
      case P::uge:
        return "Decidable.decide (" + b + " ≤ " + a + ")";
      default:
        return std::nullopt;
      }
    }
    a = asBits(cmp.getLhs());
    b = asBits(cmp.getRhs());
    switch (cmp.getPredicate()) {
    case P::ult:
      return a + ".ult " + b;
    case P::ule:
      return a + ".ule " + b;
    case P::ugt:
      return b + ".ult " + a;
    case P::uge:
      return b + ".ule " + a;
    case P::slt:
      return a + ".slt " + b;
    case P::sle:
      return a + ".sle " + b;
    case P::sgt:
      return b + ".slt " + a;
    case P::sge:
      return b + ".sle " + a;
    default:
      return std::nullopt;
    }
  }
  if (auto ext = dyn_cast<arith::ExtUIOp>(op))
    return asBits(ext.getIn()) + ".setWidth " +
           std::to_string(ext.getType().getIntOrFloatBitWidth());
  if (auto ext = dyn_cast<arith::ExtSIOp>(op))
    return asBits(ext.getIn()) + ".signExtend " +
           std::to_string(ext.getType().getIntOrFloatBitWidth());
  if (auto trunc = dyn_cast<arith::TruncIOp>(op)) {
    unsigned width = trunc.getType().getIntOrFloatBitWidth();
    if (width == 1)
      return x(0) + ".getLsbD 0";
    return x(0) + ".setWidth " + std::to_string(width);
  }
  if (auto cast = dyn_cast<arith::IndexCastUIOp>(op)) {
    if (llvm::isa<IndexType>(cast.getType()))
      return isBool(cast.getIn()) ? "(if " + x(0) + " then 1 else 0)"
                                  : x(0) + ".toNat";
    unsigned width = cast.getType().getIntOrFloatBitWidth();
    if (width == 1)
      return "(" + x(0) + " % 2 != 0)";
    return "BitVec.ofNat " + std::to_string(width) + " " + x(0);
  }
  if (auto create = dyn_cast<hw::StructCreateOp>(op)) {
    std::string text = typeName(create.getType()) + ".mk";
    for (Value v : create.getInput())
      text += " " + operand(v);
    return text;
  }
  if (auto extract = dyn_cast<hw::StructExtractOp>(op))
    return x(0) + "." + identifier(extract.getFieldName());
  if (auto inject = dyn_cast<hw::StructInjectOp>(op))
    return "{ " + x(0) + " with " + identifier(inject.getFieldName()) +
           " := " + x(1) + " }";
  if (auto constant = dyn_cast<hw::AggregateConstantOp>(op))
    return aggregate(constant.getFieldsAttr(), constant.getType());
  if (auto create = dyn_cast<hw::ArrayCreateOp>(op)) {
    std::string text = "Isakit.ofList [";
    bool first = true;
    for (Value v : llvm::reverse(create.getInputs())) {
      if (!first)
        text += ", ";
      first = false;
      text += operand(v);
    }
    return text + "]";
  }
  if (isa<hw::ArrayGetOp>(op))
    return x(0) + " " + asBits(op.getOperand(1));
  if (isa<hw::ArrayInjectOp>(op))
    return "Isakit.update " + x(0) + " " + asBits(op.getOperand(1)) + " " +
           x(2);
  if (isa<ISA::EnumEqOp>(op))
    return x(0) + " == " + x(1);
  if (isa<ub::PoisonOp>(op))
    return std::string("Inhabited.default");
  return std::nullopt;
}

/// Returns whether an operation is a constant that its uses inline.
static bool isInlined(Operation &op) {
  return isa<hw::ConstantOp, arith::ConstantOp, ISA::EnumConstantOp>(op);
}

bool Emitter::emitOp(Operation &op, unsigned indent) {
  // Constants are inlined where they are used.
  if (auto c = dyn_cast<hw::ConstantOp>(op)) {
    names[c] = "(" + literal(c.getValue()) + ")";
    return true;
  }
  if (auto c = dyn_cast<arith::ConstantOp>(op)) {
    if (llvm::isa<IndexType>(c.getType())) {
      names[c] = natLiteral(llvm::cast<IntegerAttr>(c.getValue()).getValue());
      return true;
    }
    if (auto integer = llvm::dyn_cast<IntegerAttr>(c.getValue())) {
      names[c] = "(" + literal(integer.getValue()) + ")";
      return true;
    }
    return fail(op.getLoc(), "unsupported constant");
  }
  if (auto c = dyn_cast<ISA::EnumConstantOp>(op)) {
    names[c] = typeName(c.getType()) + "." + identifier(c.getLabel());
    return true;
  }
  if (isa<scf::IfOp, scf::IndexSwitchOp>(op))
    return emitRegionOp(op, indent);
  if (auto explode = dyn_cast<hw::StructExplodeOp>(op)) {
    auto type = llvm::cast<hw::StructType>(explode.getInput().getType());
    for (auto [r, field] :
         llvm::zip(explode.getResults(), type.getElements())) {
      std::string name = fresh();
      names[r] = name;
      line(indent, "let " + name + " : " + typeName(r.getType()) +
                       " := " + operand(explode.getInput()) + "." +
                       identifier(field.name));
    }
    return true;
  }
  if (isa<ISA::CutOp, ISA::ArbitraryOp>(op)) {
    std::string method = methodFor(&op);
    std::string call = "Env." + method + " e";
    if (auto cut = dyn_cast<ISA::CutOp>(op))
      for (Value v : cut.getArgs())
        call += " " + operand(v);
    else if (!op.getResult(0).getType().isInteger(1) &&
             llvm::isa<IntegerType>(op.getResult(0).getType()))
      call += " " +
              std::to_string(op.getResult(0).getType().getIntOrFloatBitWidth());
    if (op.getNumResults() == 0) {
      line(indent, "let e := " + call);
      return true;
    }
    std::string pattern = "(e";
    for (Value r : op.getResults()) {
      std::string name = fresh();
      names[r] = name;
      pattern += ", " + name;
    }
    line(indent, "let " + pattern + ") := " + call);
    return true;
  }
  if (op.getNumResults() != 1)
    return fail(op.getLoc(), "unsupported operation " +
                                 op.getName().getStringRef() +
                                 " in a residual function");
  std::optional<std::string> expr = expression(op);
  if (!expr)
    return fail(op.getLoc(), "unsupported operation " +
                                 op.getName().getStringRef() +
                                 " in a residual function");
  std::string name = fresh();
  names[op.getResult(0)] = name;
  line(indent, "let " + name + " : " + typeName(op.getResult(0).getType()) +
                   " := " + *expr);
  return !hadError;
}

bool Emitter::emitRegionOp(Operation &op, unsigned indent) {
  bool env = usesEnv(&op);
  SmallVector<std::string> results;
  for (Value r : op.getResults()) {
    std::string name = fresh();
    names[r] = name;
    results.push_back(name);
  }
  if (results.empty() && !env)
    return true;
  std::string pattern;
  if (results.size() == 1 && !env) {
    pattern = results[0] + " : " + typeName(op.getResult(0).getType());
  } else if (results.empty()) {
    pattern = "e";
  } else {
    pattern = "(";
    if (env)
      pattern += "e, ";
    pattern += llvm::join(results, ", ") + ")";
  }
  line(indent, "let " + pattern + " :=");
  auto body = [&](Region &region, unsigned at) {
    return emitBlock(region.front(), at, env, {});
  };
  if (auto ifOp = dyn_cast<scf::IfOp>(op)) {
    line(indent + 2, "if " + operand(ifOp.getCondition()) + " then");
    if (!body(ifOp.getThenRegion(), indent + 4))
      return false;
    line(indent + 2, "else");
    if (ifOp.getElseRegion().empty()) {
      line(indent + 4, env ? "e" : "()");
      return true;
    }
    return body(ifOp.getElseRegion(), indent + 4);
  }
  auto sw = cast<scf::IndexSwitchOp>(op);
  // Conditions, which simp reduces in the same way as those of scf.if.
  std::string prefix;
  for (auto [value, region] : llvm::zip(sw.getCases(), sw.getCaseRegions())) {
    line(indent + 2, prefix + "if " + operand(sw.getArg()) + " = " +
                         std::to_string(uint64_t(value)) + " then");
    if (!body(region, indent + 4))
      return false;
    prefix = "else ";
  }
  if (prefix.empty())
    return body(sw.getDefaultRegion(), indent + 2);
  line(indent + 2, "else");
  return body(sw.getDefaultRegion(), indent + 4);
}

/// Emits the operations of a block and the value it yields or returns.
bool Emitter::emitBlock(Block &block, unsigned indent, bool env,
                        func::FuncOp func,
                        std::optional<Block::iterator> from) {
  // The tail of a long block is a definition of its own, which bounds the
  // size and nesting of each definition.
  constexpr unsigned kPartWeight = 200;
  unsigned rest = 0;
  for (Operation &op :
       llvm::make_range(from.value_or(block.begin()), block.end()))
    rest += weight(op);
  for (Operation &op :
       llvm::make_range(from.value_or(block.begin()), block.end())) {
    if (emitted >= kPartWeight && rest >= kPartWeight / 4 &&
        !op.hasTrait<OpTrait::IsTerminator>())
      return outline(block, op.getIterator(), indent, env, func);
    rest -= weight(op);
    if (!op.getNumRegions() && !isInlined(op))
      ++emitted;
    if (auto yield = dyn_cast<scf::YieldOp>(op)) {
      SmallVector<std::string> values;
      if (env)
        values.push_back("e");
      for (Value v : yield.getResults())
        values.push_back(operand(v));
      if (values.size() == 1)
        line(indent, values[0]);
      else
        line(indent, "(" + llvm::join(values, ", ") + ")");
      return !hadError;
    }
    if (auto ret = dyn_cast<func::ReturnOp>(op))
      return emitReturn(ret, indent, func);
    if (op.hasTrait<OpTrait::IsTerminator>())
      return fail(op.getLoc(), "unstructured control flow in a residual "
                               "function");
    if (!emitOp(op, indent))
      return false;
  }
  return fail(block.getParentOp()->getLoc(), "block without a terminator");
}

unsigned Emitter::weight(Operation &op) {
  auto it = weights.find(&op);
  if (it != weights.end())
    return it->second;
  unsigned w = isInlined(op) ? 0 : 1;
  for (Region &region : op.getRegions())
    for (Block &block : region)
      for (Operation &inner : block)
        w += weight(inner);
  weights[&op] = w;
  return w;
}

/// Emits a call of a definition that computes the tail of a block from the
/// values the tail uses that are defined before it.
bool Emitter::outline(Block &block, Block::iterator start, unsigned indent,
                      bool env, func::FuncOp func) {
  Part part{identifier(current.getSymName()) + ".part" +
                std::to_string(parts.size() + 1),
            &block,
            start,
            {},
            "",
            env,
            func};
  llvm::SetVector<Value> used;
  DenseSet<Operation *> inside;
  for (Operation &op : llvm::make_range(start, block.end()))
    op.walk([&](Operation *inner) {
      inside.insert(inner);
      for (Value v : inner->getOperands())
        used.insert(v);
    });
  for (Value v : used) {
    Operation *def = v.getDefiningOp();
    if (def && inside.contains(def))
      continue;
    if (bound.contains(names.lookup(v)))
      part.parameters.push_back(v);
  }
  if (func) {
    part.type = "Result E";
  } else {
    SmallVector<std::string> types;
    if (env)
      types.push_back("E");
    for (Type t : block.getParentOp()->getResultTypes())
      types.push_back(typeName(t));
    part.type = types.size() == 1 ? types[0] : llvm::join(types, " × ");
  }
  std::string call = part.name + " " + arguments;
  for (Value v : part.parameters)
    call += " " + names.lookup(v);
  line(indent, call);
  parts.push_back(std::move(part));
  return !hadError;
}

bool Emitter::emitReturn(func::ReturnOp op, unsigned indent,
                         func::FuncOp func) {
  std::string outcome;
  SmallVector<std::string> extra;
  // The updates of each field, with the updates of elements of an array
  // applied in order.
  llvm::MapVector<StringRef, std::string> updates;
  for (auto [i, v] : llvm::enumerate(op.getOperands())) {
    StringRef name =
        func.getResultAttrOfType<StringAttr>(i, "isa.output").getValue();
    if (name == "outcome") {
      outcome = operand(v);
      continue;
    }
    if (name.consume_front("payload:")) {
      extra.push_back(identifier("payload_" + name.str()) +
                      " := " + operand(v));
      continue;
    }
    const Place &place = iface->placeOf(name);
    std::string value = operand(v);
    // A bounded integer narrower than its field is sign extended.
    Type field = iface->typeAt(place);
    if (field != v.getType())
      value = "(" + value + ".signExtend " +
              std::to_string(field.getIntOrFloatBitWidth()) + ")";
    if (!place.index) {
      updates[place.field] = value;
      continue;
    }
    std::string &update = updates[place.field];
    if (update.empty())
      update = "s." + place.field;
    update = "(Isakit.update " + update + " " + indexLiteral(place) + " " +
             value + ")";
  }
  std::string state = "s";
  if (!updates.empty()) {
    SmallVector<std::string> assigns;
    for (auto &[field, value] : updates)
      assigns.push_back(field.str() + " := " + value);
    state = "{ s with " + llvm::join(assigns, ", ") + " }";
  }
  std::string text =
      "{ outcome := " + outcome + ", state := " + state + ", env := e";
  for (std::string &e : extra)
    text += ", " + e;
  line(indent, text + " }");
  return !hadError;
}

bool Emitter::emitFunction(func::FuncOp func) {
  names.clear();
  bound.clear();
  counter = 0;
  current = func;
  parts.clear();
  weights.clear();
  emitted = 0;
  if (!func.getBody().hasOneBlock())
    return fail(func.getLoc(),
                "unstructured control flow in " + func.getSymName());
  bool encoded = takesInstruction(func);
  signature = std::string(" {E : Type} [Env E] (s : State) (e : E)") +
              (encoded ? " (enc : " + windowType() + ")" : "");
  arguments = encoded ? "s e enc" : "s e";
  if (func->hasAttr("isa.fixed"))
    line(0, "/-- This model takes zero for an ARBITRARY integer without a "
            "range, so it\n  holds for that choice only. -/");
  line(0,
       "def " + identifier(func.getSymName()) + signature + " : Result E :=");
  Block &entry = func.getBody().front();
  for (auto [i, arg] : llvm::enumerate(entry.getArguments())) {
    StringRef name =
        func.getArgAttrOfType<StringAttr>(i, "isa.input").getValue();
    std::string type = typeName(arg.getType());
    if (name.consume_front("encoding[")) {
      auto [high, low] = name.drop_back().split(':');
      unsigned h = 0, l = 0;
      high.getAsInteger(10, h);
      low.getAsInteger(10, l);
      std::string v = fresh();
      names[arg] = v;
      if (arg.getType().isInteger(1))
        line(2, "let " + v + " : Bool := enc.getLsbD " + std::to_string(l));
      else
        line(2, "let " + v + " : " + type + " := enc.extractLsb' " +
                    std::to_string(l) + " " + std::to_string(h - l + 1));
      continue;
    }
    if (name.consume_front("impdef:")) {
      std::string method =
          addMethod({Method::Kind::Impdef,
                     "impdef_" + name.str(),
                     "",
                     false,
                     {},
                     {},
                     {arg.getType()},
                     name.str()},
                    "impdef " + name.str() + " " + typeName(arg.getType()));
      std::string v = fresh();
      names[arg] = v;
      line(2, "let " + v + " : " + type + " := Env." + method + " e");
      continue;
    }
    const Place &place = iface->placeOf(name);
    if (!place.index && iface->typeAt(place) == arg.getType()) {
      names[arg] = "s." + place.field;
      continue;
    }
    // A bounded integer of a wider field is truncated, which keeps its value
    // in a valid state.
    if (!place.index) {
      std::string v = fresh();
      names[arg] = v;
      line(2, "let " + v + " : " + type + " := s." + place.field +
                  ".setWidth " +
                  std::to_string(arg.getType().getIntOrFloatBitWidth()));
      continue;
    }
    std::string v = fresh();
    names[arg] = v;
    line(2, "let " + v + " : " + type + " := s." + place.field + " " +
                indexLiteral(place));
  }
  if (!emitBlock(entry, 2, false, func))
    return false;
  line(0, "");
  // Each part follows the parts it calls and precedes its caller.
  std::string main = std::move(out);
  SmallVector<std::string> texts;
  for (size_t i = 0; i < parts.size(); ++i) {
    Part part = parts[i];
    out.clear();
    emitted = 0;
    std::string header = "def " + part.name + signature;
    for (Value v : part.parameters)
      header += " (" + names.lookup(v) + " : " + typeName(v.getType()) + ")";
    line(0, header + " : " + part.type + " :=");
    if (!emitBlock(*part.block, 2, part.env, part.func, part.start))
      return false;
    line(0, "");
    texts.push_back(std::move(out));
  }
  out.clear();
  for (std::string &text : llvm::reverse(texts))
    out += text;
  out += main;
  return true;
}

//===----------------------------------------------------------------------===//
// The model
//===----------------------------------------------------------------------===//

void Emitter::emitEnum(ISA::EnumType enumType, llvm::raw_ostream &os) {
  os << "inductive " << typeName(enumType) << " where\n";
  for (Attribute label : enumType.getLabels())
    os << "  | " << identifier(llvm::cast<StringAttr>(label).getValue())
       << "\n";
  os << "  deriving DecidableEq, Repr, Inhabited\n\n";
}

/// Writes the types that the roots use, and the state unless another module
/// declares it.
void Emitter::emitDeclarations(llvm::raw_ostream &os) {
  for (ISA::EnumType enumType : enums)
    if (options.state.empty() || !stateEnums.contains(enumType))
      emitEnum(enumType, os);
  os << "inductive Outcome where\n";
  for (const std::string &o : iface->outcomes)
    os << "  | " << identifier(o) << "\n";
  os << "  deriving DecidableEq, Repr, Inhabited\n\n";
  for (hw::StructType structType : structs) {
    os << "structure " << structNames[structType] << " where\n";
    bool function = false;
    for (auto field : structType.getElements()) {
      os << "  " << identifier(field.name.getValue()) << " : "
         << typeName(field.type) << "\n";
      function |= llvm::isa<hw::ArrayType>(field.type);
    }
    os << (function ? "  deriving Inhabited\n\n"
                    : "  deriving DecidableEq, Repr, Inhabited\n\n");
  }
  if (options.state.empty())
    emitState(os);
}

/// Writes the structure of the state and State.Valid.
void Emitter::emitState(llvm::raw_ostream &os) {
  // The nested structures of the state, the deepest first, each named after
  // its access path.
  llvm::StringMap<std::string> typeOfInterior;
  llvm::StringSet<> typeNames;
  for (ISA::EnumType enumType : enums)
    typeNames.insert(typeName(enumType));
  for (hw::StructType structType : structs)
    typeNames.insert(structNames[structType]);
  SmallVector<std::string> order(iface->interiors.begin(),
                                 iface->interiors.end());
  llvm::stable_sort(order, [](const std::string &a, const std::string &b) {
    return llvm::count(a, '.') > llvm::count(b, '.');
  });
  for (const std::string &interior : order) {
    std::string base = structureName(interior);
    std::string name = base;
    for (unsigned k = 1; typeNames.contains(name); ++k)
      name = base + "_" + std::to_string(k);
    typeNames.insert(name);
    typeOfInterior[interior] = name;
  }
  // The members of each structure in order of first use, by its access path.
  llvm::StringMap<SmallVector<std::string>> children;
  for (const StateField &field : iface->fields) {
    StringRef path = field.name;
    for (size_t end = path.find('.');; end = path.find('.', end + 1)) {
      StringRef prefix = path.substr(0, end);
      size_t dot = prefix.rfind('.');
      StringRef up = dot == StringRef::npos ? "" : prefix.substr(0, dot);
      SmallVector<std::string> &list = children[up];
      if (!llvm::is_contained(list, prefix.str()))
        list.push_back(prefix.str());
      if (end == StringRef::npos)
        break;
    }
  }
  auto declare = [&](StringRef parent, StringRef name) {
    os << "structure " << name << " where\n";
    SmallVector<std::string> list = children.lookup(parent);
    for (const std::string &path : list) {
      StringRef leaf = StringRef(path).rsplit('.').second;
      if (leaf.empty())
        leaf = path;
      auto it = typeOfInterior.find(path);
      os << "  " << leaf << " : "
         << (it != typeOfInterior.end() ? it->second
                                        : typeName(iface->field(path).type))
         << "\n";
    }
    if (list.empty())
      os << "  dummy : Unit := ()\n";
    os << "  deriving Inhabited\n\n";
  };
  for (const std::string &interior : order)
    declare(interior, typeOfInterior[interior]);
  declare("", "State");
  os << "/-- The states for which the model is faithful. -/\n";
  os << "def State.Valid (s : State) : Prop :=\n  ";
  SmallVector<std::string> conjuncts;
  for (const StateField &field : iface->fields) {
    if (!field.range)
      continue;
    std::string v = "s." + field.name + ".toInt";
    conjuncts.push_back("(" + llvm::toString(field.range->first, 10, true) +
                        " : Int) ≤ " + v);
    conjuncts.push_back(
        v + " ≤ (" + llvm::toString(field.range->second, 10, true) + " : Int)");
  }
  os << (conjuncts.empty() ? "True" : llvm::join(conjuncts, " ∧ ")) << "\n\n";
  // Goals show a state as another one with the fields that differ. The fields
  // that record the instruction in progress are not among them.
  auto display = [&](const std::string &type, ArrayRef<StringRef> progress,
                     ArrayRef<StringRef> idle) {
    auto list = [&](ArrayRef<StringRef> names) {
      SmallVector<std::string> present;
      for (StringRef name : names)
        if (llvm::is_contained(children.lookup(""), name.str()))
          present.push_back("`" + name.str());
      return "[" + llvm::join(present, ", ") + "]";
    };
    os << "@[app_delab " << type << ".mk] def delab" << type
       << " : Lean.PrettyPrinter.Delaborator.Delab :=\n  Isakit.delabState "
       << list(progress) << " " << list(idle) << "\n\n";
  };
  for (const std::string &interior : order)
    display(typeOfInterior[interior], {}, {});
  display("State",
          {"Branchtypetaken", "BTypeNext", "BTypeCompatible", "InGuardedPage",
           "Repeat_String_RF_Pending", "Next_IP", "X86__Window", "Branch_Taken",
           "CET_Tracker_Updated", "Committed_To_Task_Switch",
           "Concurrent_Exception", "Default_Error_Code",
           "FRED__Event_Delivery_In_Progress",
           "Saving_Task_State_During_Task_Switch"},
          {"Repeat_String_Operation", "MSRLIST__In_Process"});
  emitRegisters(os);
}

/// Writes the instance of the registers that the calling convention of the
/// architecture uses, when the state has them, with a lemma of isakit_exec for
/// each. A model of Arm code has the instance when its configuration pins the
/// machine to SP_EL0. The control registers are every field that is not known
/// to be one that calls change.
void Emitter::emitRegisters(llvm::raw_ostream &os) {
  auto has = [&](StringRef name, uint64_t length = 0, unsigned width = 0) {
    auto it = llvm::find_if(iface->fields, [&](const StateField &field) {
      return field.name == name;
    });
    if (it == iface->fields.end())
      return false;
    if (!width)
      return true;
    if (!length)
      return it->type.isInteger(width);
    auto array = llvm::dyn_cast<hw::ArrayType>(it->type);
    return array && indexWidth(array.getNumElements()) == indexWidth(length) &&
           array.getElementType().isInteger(width);
  };
  auto pins = module->getAttrOfType<DictionaryAttr>("isa.pinned");
  auto pinned = [&](StringRef path, StringRef value) {
    auto text = pins ? pins.getAs<StringAttr>(path) : StringAttr();
    return text && text.getValue() == value;
  };
  std::string arch;
  SmallVector<std::pair<std::string, std::string>> registers;
  // The fields that calls change, with the values that replace them.
  SmallVector<std::pair<StringRef, std::string>> changed;
  auto change = [&](ArrayRef<StringRef> names) {
    for (StringRef name : names)
      if (has(name))
        changed.push_back({name, "default"});
  };
  if (has("R", 31, 64) && has("SP_EL0", 0, 64) && has("PC", 0, 64) &&
      has("Z", 32, 2048) &&
      (pinned("PSTATE.EL", "00") || pinned("PSTATE.SP", "0"))) {
    arch = "AArch64";
    registers = {{"x", "s.R"},
                 {"sp", "s.SP_EL0"},
                 {"pc", "s.PC"},
                 {"v", "fun i => (s.Z i).extractLsb' 0 128"}};
    change({"R", "SP_EL0", "PC", "Z", "P", "FFR", "FPSR", "FPMR", "PSTATE.N",
            "PSTATE.Z", "PSTATE.C", "PSTATE.V", "Branchtypetaken", "BTypeNext",
            "InGuardedPage", "BTypeCompatible", "EventRegister"});
  } else if (has("GPR", 32, 64) && has("RIP", 0, 64) && has("RFLAGS", 0, 64) &&
             has("Repeat_String_Operation", 0, 1) &&
             has("MSRLIST__In_Process", 0, 1)) {
    arch = "X86";
    registers = {{"gpr", "s.GPR"},
                 {"rip", "s.RIP"},
                 {"rflags", "s.RFLAGS"},
                 {"ready", "(s.Repeat_String_Operation = false ∧ "
                           "s.MSRLIST__In_Process = false)"},
                 {"idle", "(s.MSRLIST__In_Process = false)"}};
    change({"GPR",
            "RIP",
            "RFLAGS",
            "ZMM",
            "K",
            "FP87",
            "FP87_Status",
            "FP87_Tag_Word",
            "FP87_FCS",
            "FP87_FDP",
            "FP87_FDS",
            "FP87_FIP",
            "FP87_FOP",
            "Repeat_String_Operation",
            "Repeat_String_RF_Pending",
            "MSRLIST__In_Process",
            "Next_IP",
            "X86__Window",
            "Branch_Taken",
            "CET_Tracker_Updated",
            "Committed_To_Task_Switch",
            "Concurrent_Exception.valid",
            "Default_Error_Code",
            "FRED__Event_Delivery_In_Progress",
            "Saving_Task_State_During_Task_Switch"});
    if (has("MXCSR", 0, 32))
      changed.push_back({"MXCSR", "s.MXCSR &&& 0xFFFFFFC0#32"});
  } else {
    return;
  }
  std::string control = "{ s with";
  for (auto [i, field] : llvm::enumerate(changed))
    control += (i ? ", " : " ") + field.first.str() + " := " + field.second;
  registers.push_back({"control", control + " }"});
  std::string name = "Isakit." + arch + ".Registers";
  os << "instance registers : " << name << " State where\n";
  for (auto &[field, value] : registers)
    os << "  " << field << " s := " << value << "\n";
  if (arch == "X86")
    os << "  idle_of_ready _ h := h.2\n";
  os << "\n";
  for (auto &[field, value] : registers)
    os << "@[isakit_exec] theorem registers_" << field << " (s : State) :\n    "
       << name << "." << field << " s = " << value << " := rfl\n\n";
}

/// The number of roots or instructions that one definition of a decision tree
/// tests in order.
static constexpr size_t leafSize = 16;

/// Writes the definition `name` that runs the first of the roots whose
/// encoding the instruction matches, after the definitions it refers to. Many
/// roots are divided by a bit of the instruction, so that the decoding of an
/// instruction unfolds few comparisons. A root whose encoding leaves the bit
/// free is on both sides, and a bit that few roots fix divides none.
void Emitter::emitDecoder(ArrayRef<func::FuncOp> roots, const std::string &name,
                          llvm::raw_ostream &os) {
  std::string header =
      "def " + name +
      " {E : Type} [Env E] (s : State) (e : E) (instr : " + windowType() +
      ") : Result E :=\n";
  std::optional<unsigned> best;
  size_t bestSize = roots.size();
  if (roots.size() > leafSize) {
    SmallVector<Encoding> encodings;
    for (func::FuncOp func : roots)
      encodings.push_back(*encodingOf(func));
    for (unsigned bit = 0; bit < iface->window; ++bit) {
      size_t ones = 0, zeros = 0;
      for (const Encoding &encoding : encodings) {
        ones += !encoding.mask[bit] || encoding.value[bit];
        zeros += !encoding.mask[bit] || !encoding.value[bit];
      }
      size_t size = std::max(ones, zeros);
      if (size < bestSize && ones + zeros <= roots.size() + roots.size() / 4) {
        bestSize = size;
        best = bit;
      }
    }
  }
  if (best) {
    SmallVector<func::FuncOp> sides[2];
    for (func::FuncOp func : roots) {
      Encoding encoding = *encodingOf(func);
      for (bool one : {false, true})
        if (!encoding.mask[*best] || encoding.value[*best] == one)
          sides[one].push_back(func);
    }
    std::string prefix = name == "step" ? "step_node_" : name;
    for (bool one : {false, true})
      emitDecoder(sides[one], prefix + (one ? "1" : "0"), os);
    os << header << "  if instr.getLsbD " << *best << " then " << prefix
       << "1 s e instr else " << prefix << "0 s e instr\n\n";
    return;
  }
  os << header;
  for (func::FuncOp func : roots) {
    std::optional<Encoding> encoding = encodingOf(func);
    if (encoding->mask.isAllOnes() && encoding->exclude.empty())
      os << "  if instr == " << literal(encoding->value);
    else
      os << "  if instr &&& " << literal(encoding->mask)
         << " == " << literal(encoding->value);
    for (auto &[mask, value] : encoding->exclude)
      os << " && !(instr &&& " << literal(mask) << " == " << literal(value)
         << ")";
    os << " then " << rootName(func) << " s e instr else\n";
  }
  os << "  { outcome := .Undecoded, state := s, env := e }\n\n";
}

void Emitter::emitStep(llvm::raw_ostream &os) {
  SmallVector<func::FuncOp> encoded;
  for (func::FuncOp func : iface->roots)
    if (encodingOf(func))
      encoded.push_back(func);
  emitDecoder(encoded, "step", os);
}

/// Returns the field of the state that holds the address of the instruction,
/// which is RIP in a model of x86-64 and PC in the others, or an empty string.
std::string Emitter::pcField() const { return advanceOf(module, *iface).pc; }

/// Writes `stepAdvance`, which runs `step` and advances the PC past an
/// instruction that retires without branching, and returns whether the model
/// has it.
bool Emitter::emitStepAdvance(llvm::raw_ostream &os) {
  Advance advance = advanceOf(module, *iface);
  if (advance.kind == Advance::Kind::None) {
    if (!advance.reason.empty())
      err << "lean warning: no stepAdvance, since " << advance.reason << "\n";
    return false;
  }
  std::string pc = advance.pc;
  if (advance.kind == Advance::Kind::Self) {
    os << "/-- Runs `step`, whose roots advance the " << pc
       << " themselves. -/\n";
    os << "def stepAdvance {E : Type} [Env E] (s : State) (e : E) "
          "(instr : "
       << windowType() << ") : Result E :=\n";
    os << "  step s e instr\n\n";
    return true;
  }
  std::string payloads;
  for (auto &[name, type] : iface->payloads)
    payloads += ", " + identifier("p_" + name.str());
  os << "/-- Runs `step` and advances the PC past an instruction that retires\n"
        "without branching, which the Arm pseudocode does outside the\n"
        "instruction. -/\n";
  os << "def stepAdvance {E : Type} [Env E] (s : State) (e : E) "
        "(instr : BitVec 32) : Result E :=\n";
  if (advance.kind == Advance::Kind::Plain) {
    os << "  match step s e instr with\n";
    os << "  | ⟨o, s', e'" << payloads << "⟩ =>\n";
    os << "    ⟨o, { s' with PC := if o = .Retired then s.PC + 4 else s'.PC }, e'"
       << payloads << "⟩\n\n";
    return true;
  }
  std::string marker =
      typeName(iface->field("Branchtypetaken").type) + ".BranchType_UNKNOWN";
  // The test for a branch is inside the fields of the state, so that the
  // outcome of a branch on a condition that a proof leaves symbolic is still
  // the outcome of the root.
  std::string branched = "s'.Branchtypetaken = " + marker;
  os << "  match step { s with Branchtypetaken := " << marker
     << " } e instr with\n";
  os << "  | ⟨o, s', e'" << payloads << "⟩ =>\n";
  os << "    ⟨o, { s' with\n";
  os << "      PC := if " << branched
     << " then\n        (if o = .Retired then s.PC + 4 else s'.PC) else "
        "s'.PC,\n";
  os << "      Branchtypetaken := if " << branched
     << " then s.Branchtypetaken\n        else s'.Branchtypetaken }, e'"
     << payloads << "⟩\n\n";
  return true;
}

/// Writes an instance of Env for Isakit.MemEnv when the model has no methods
/// or every method is a memory access of one of three conventions or a
/// choice, with a lemma of isakit_exec for each method. The Arm pseudocode
/// reads and writes `Mem`, whose access descriptor the instance ignores, and
/// `AArch64_TakeException` ends an instruction and keeps the environment. In
/// the RISC-V user configuration, the instance answers the physical accesses
/// `mem_read`, `mem_write_ea`, and `mem_write_value` at their address with
/// `Ok`, gives the virtual address of an exception for `exception_vaddr`, and
/// keeps the environment for the cuts `isakit_trap`, `isakit_unretired`,
/// `isakit_wait`, and `isakit_model_error`, which end instructions. In the
/// x86-64 user configuration, the instance answers `X86::Read_Memory` and
/// `X86::Write_Memory` at their linear address. A choice takes the next number
/// of the environment. Returns whether the model has the instance.
bool Emitter::emitMemoryEnv(llvm::raw_ostream &os) {
  // The binders, the arguments, and the answer of a method.
  struct Answer {
    std::string binders;
    std::string args;
    std::string value;
  };
  auto byteWidth = [](Type type) -> std::optional<unsigned> {
    auto integer = llvm::dyn_cast_or_null<IntegerType>(type);
    if (!integer || integer.getWidth() % 8)
      return std::nullopt;
    return integer.getWidth();
  };
  // The type of a field of a structure, or null.
  auto fieldType = [](Type type, StringRef name) -> Type {
    if (auto structType = llvm::dyn_cast<hw::StructType>(type))
      for (auto field : structType.getElements())
        if (field.name.getValue() == name)
          return field.type;
    return {};
  };
  // Whether a type is a structure with a 64-bit field of a name, as
  // `physaddr` and `virtaddr` are.
  auto isAddress = [&](Type type, StringRef name) {
    Type field = fieldType(type, name);
    return field && field.isInteger(64);
  };
  // The type of the value of a `result` structure, or null.
  auto okType = [&](Type type) -> Type {
    auto structType = llvm::dyn_cast<hw::StructType>(type);
    auto tag = llvm::dyn_cast_or_null<ISA::EnumType>(fieldType(type, "tag"));
    if (!structType || structType.getElements().size() != 3 || !tag ||
        !llvm::is_contained(tag.getLabels(),
                            StringAttr::get(type.getContext(), "Ok")) ||
        !fieldType(type, "Err"))
      return {};
    return fieldType(type, "Ok");
  };
  auto ok = [&](const std::string &value) {
    return "{ tag := .Ok, Ok := " + value + ", Err := default }";
  };
  auto load = [](const std::string &address, unsigned width) {
    std::string access = address + " " + std::to_string(width);
    return std::pair("m.loaded " + access, "m.mem.read " + access);
  };
  auto store = [](const std::string &address, unsigned width,
                  const std::string &value) {
    return "m.stored " + address + " " + std::to_string(width) + " " + value;
  };
  // The value of a boolean or an enumeration that a number chooses, so that
  // some number chooses each of them.
  auto choice = [&](Type type) -> std::string {
    if (type.isInteger(1))
      return "m.choice != 0";
    auto labels = llvm::cast<ISA::EnumType>(type).getLabels();
    std::string text = "match m.choice with";
    for (auto [i, label] : llvm::enumerate(labels))
      text += " | " + (i + 1 < labels.size() ? std::to_string(i) : "_") +
              " => " + typeName(type) + "." +
              identifier(llvm::cast<StringAttr>(label).getValue());
    return text;
  };
  auto answerOf = [&](const Method &m) -> std::optional<Answer> {
    if (m.kind == Method::Kind::Choice)
      return Answer{"(m : Isakit.MemEnv)", "m",
                    "(m.chosen, " + choice(m.results.front()) + ")"};
    if (m.kind == Method::Kind::Bits)
      return Answer{"(m : Isakit.MemEnv) (n : Nat)", "m n",
                    "(m.chosen, BitVec.ofNat n m.choice)"};
    if (m.kind != Method::Kind::Cut)
      return std::nullopt;
    const SmallVector<Type> &ops = m.operands;
    bool arm = m.callee == "Mem";
    // The operands of `Mem` are the value of a write, the address, and the
    // access descriptor, and the others are numbered.
    SmallVector<std::string> names;
    if (arm && ops.size() == (m.setter ? 3u : 2u))
      names = m.setter ? SmallVector<std::string>{"v", "a", "d"}
                       : SmallVector<std::string>{"a", "d"};
    else
      for (unsigned i = 0; i < ops.size(); ++i)
        names.push_back("a" + std::to_string(i));
    Answer a;
    a.binders = "(m : Isakit.MemEnv)";
    a.args = "m";
    for (auto [name, type] : llvm::zip(names, ops)) {
      a.binders += " (" + name + " : " + typeName(type) + ")";
      a.args += " " + name;
    }
    if (arm) {
      unsigned address = m.setter ? 1 : 0;
      std::optional<unsigned> w = byteWidth(
          m.setter ? (ops.empty() ? Type() : ops.front())
                   : (m.results.empty() ? Type() : m.results.front()));
      if (ops.size() != address + 2 || !ops[address].isInteger(64) ||
          m.results.size() != (m.setter ? 0 : 1) || !w)
        return std::nullopt;
      auto [env, value] = load("a", *w);
      a.value = m.setter ? store("a", *w, "v") : "(" + env + ", " + value + ")";
      return a;
    }
    if (m.callee == "mem_read" && ops.size() == 8 &&
        isAddress(ops[3], "Physaddr") && m.results.size() == 1) {
      std::optional<unsigned> w = byteWidth(okType(m.results.front()));
      if (!w)
        return std::nullopt;
      auto [env, value] = load("a3.Physaddr", *w);
      a.value = "(" + env + ", " + ok(value) + ")";
      return a;
    }
    if (m.callee == "mem_write_ea" && ops.size() == 8 &&
        isAddress(ops[0], "Physaddr") && m.results.size() == 1 &&
        okType(m.results.front())) {
      a.value = "(m, " + ok("default") + ")";
      return a;
    }
    if (m.callee == "mem_write_value" && ops.size() == 9 &&
        isAddress(ops[0], "Physaddr") && byteWidth(ops[2]) &&
        m.results.size() == 1 && okType(m.results.front()) &&
        okType(m.results.front()).isInteger(1)) {
      a.value = "(" + store("a0.Physaddr", *byteWidth(ops[2]), "a2") + ", " +
                ok("true") + ")";
      return a;
    }
    if (m.callee == "exception_vaddr" && ops.size() == 4 &&
        isAddress(ops[1], "Virtaddr") && isAddress(ops[2], "Physaddr") &&
        isAddress(ops[3], "Physaddr") && m.results.size() == 1 &&
        m.results.front().isInteger(64)) {
      a.value = "(m, a1.Virtaddr + (a3.Physaddr - a2.Physaddr))";
      return a;
    }
    if ((m.callee == "AArch64_TakeException" || m.callee == "isakit_trap" ||
         m.callee == "isakit_unretired" || m.callee == "isakit_wait" ||
         m.callee == "isakit_model_error") &&
        m.results.empty()) {
      a.value = "m";
      return a;
    }
    if (m.callee == "X86::Read_Memory" && ops.size() == 2 &&
        ops[0].isInteger(64) && m.results.size() == 1) {
      std::optional<unsigned> w = byteWidth(m.results.front());
      if (!w)
        return std::nullopt;
      auto [env, value] = load("a0", *w);
      a.value = "(" + env + ", " + value + ")";
      return a;
    }
    if (m.callee == "X86::Write_Memory" && ops.size() == 3 &&
        ops[0].isInteger(64) && byteWidth(ops[2]) && m.results.empty()) {
      a.value = store("a0", *byteWidth(ops[2]), "a2");
      return a;
    }
    return std::nullopt;
  };
  std::vector<Answer> answers;
  bool arm = false, x86 = false, cuts = false;
  for (const Method &m : methods) {
    cuts |= m.kind == Method::Kind::Cut;
    std::optional<Answer> answer = answerOf(m);
    if (!answer)
      return false;
    arm |= m.callee == "Mem" || m.callee == "AArch64_TakeException";
    x86 |= StringRef(m.callee).starts_with("X86::");
    answers.push_back(std::move(*answer));
  }
  if (arm && llvm::any_of(methods, [](const Method &m) {
        return m.kind == Method::Kind::Cut && m.callee != "Mem" &&
               m.callee != "AArch64_TakeException";
      }))
    return false;
  if (!cuts)
    os << "/-- The environment of a flat memory, which the model does not "
          "access. -/\n";
  else if (arm)
    os << "/-- The environment of a flat memory, which answers every access "
          "to `Mem`,\nignores its access descriptor, and keeps the memory when "
          "an "
          "exception ends\nan instruction. -/\n";
  else if (x86)
    os << "/-- The environment of a flat memory at linear addresses, which "
          "answers every\naccess at its address. -/\n";
  else
    os << "/-- The environment of a flat memory, which answers every "
          "physical access at its\naddress, reports the virtual address of "
          "an exception, and keeps the memory\nat the end of an instruction "
          "that traps. -/\n";
  if (methods.empty()) {
    os << "instance memoryEnv : Env Isakit.MemEnv := {}\n\n";
    return true;
  }
  os << "instance memoryEnv : Env Isakit.MemEnv where\n";
  for (auto [m, answer] : llvm::zip(methods, answers))
    os << "  " << m.name << " " << answer.args << " := " << answer.value
       << "\n";
  os << "\n";
  for (auto [m, answer] : llvm::zip(methods, answers))
    os << "@[isakit_exec] theorem memoryEnv_" << m.name << " " << answer.binders
       << " :\n    Env." << m.name << " " << answer.args << " = "
       << answer.value << " := rfl\n\n";
  return true;
}

/// Returns a hexadecimal bitvector literal.
static std::string hexLiteral(uint64_t v, unsigned width) {
  return "0x" + llvm::utohexstr(v, /*LowerCase=*/true) + "#" +
         std::to_string(width);
}

/// Returns the hexadecimal digits of an instruction window, all eight for a
/// word of 32 bits.
static std::string windowDigits(const APInt &window) {
  std::string digits = llvm::toString(window, 16, /*Signed=*/false,
                                      /*formatAsCLiteral=*/false,
                                      /*UpperCase=*/false);
  if (window.getBitWidth() == 32 && digits.size() < 8)
    digits.insert(0, 8 - digits.size(), '0');
  return digits;
}

/// Returns the literal of an instruction window.
static std::string windowLiteral(const APInt &window) {
  return "0x" + windowDigits(window) + "#" +
         std::to_string(window.getBitWidth());
}

/// Returns the field of `Symbols` that a relocation refers to. A name that the
/// structure generates or that is not a name of Lean has another character.
static std::string symbolField(const Relocation &relocation) {
  std::string name =
      identifier((relocation.got ? "got_" : "") + relocation.symbol);
  static const llvm::StringSet<> generated = {
      "_",       "mk",        "rec",         "recOn",          "casesOn",
      "ctorIdx", "toCtorIdx", "noConfusion", "noConfusionType"};
  return generated.contains(name) ? name + "_" : name;
}

/// Returns the name of a symbol in a comment, which it does not end.
static std::string symbolComment(const Relocation &relocation) {
  std::string name = relocation.symbol;
  llvm::replace(name, '`', '_');
  for (size_t at; (at = name.find("-/")) != std::string::npos;)
    name[at] = '_';
  return "`" + name + "`";
}

/// Returns the value of a relocation of the instruction at an offset of the
/// program loaded at `base`.
static std::string linkedValue(const Relocation &relocation, uint64_t offset) {
  std::string address = "sym." + symbolField(relocation);
  if (relocation.addend > 0)
    address = "(" + address + " + " + hexLiteral(relocation.addend, 64) + ")";
  else if (relocation.addend < 0)
    address = "(" + address + " - " + hexLiteral(-relocation.addend, 64) + ")";
  std::string origin = "base";
  if (uint64_t at = offset + relocation.origin)
    origin = "(base + " + hexLiteral(at, 64) + ")";
  switch (relocation.kind) {
  case Relocation::Kind::Address:
    return address;
  case Relocation::Kind::Distance:
    return "(" + address + " - " + origin + ")";
  case Relocation::Kind::PageDistance:
    return "(Isakit.page " + address + " - Isakit.page " + origin + ")";
  }
  llvm_unreachable("unknown relocation kind");
}

/// Returns the condition that a value fits the fields of a relocation between
/// two strings, or nothing when every address does.
static std::string fits(const Relocation &relocation, const std::string &value,
                        const std::string &before, const std::string &after) {
  if (relocation.bits == 64 && relocation.align == 0)
    return "";
  return before + "Isakit.Fits " + std::to_string(relocation.bits) + " " +
         std::to_string(relocation.align) + " " + value + after;
}

/// Returns the window of an instruction with a value in the fields of its
/// relocation.
static std::string linkedWindow(const Instruction &inst,
                                const std::string &value) {
  std::vector<Relocation::Field> fields = inst.relocation->fields;
  llvm::sort(fields, [](const Relocation::Field &a,
                        const Relocation::Field &b) { return a.bit > b.bit; });
  unsigned width = inst.window.getBitWidth();
  std::string parts;
  unsigned end = width;
  auto literal = [&](unsigned bit) {
    if (bit == end)
      return;
    parts +=
        (parts.empty() ? "" : " ++ ") + std::string("0x") +
        llvm::toString(inst.window.extractBits(end - bit, bit), 16, false) +
        "#" + std::to_string(end - bit);
  };
  for (const Relocation::Field &field : fields) {
    literal(field.bit + field.width);
    parts += (parts.empty() ? "" : " ++ ") + value + ".extractLsb' " +
             std::to_string(field.shift) + " " + std::to_string(field.width);
    end = field.bit;
  }
  literal(0);
  return "(" + parts + " : BitVec " + std::to_string(width) + ")";
}

/// Writes the symbols that the program refers to, the conditions under which a
/// linker can write their values into its instructions, and `link`, which does.
bool Emitter::emitLink(llvm::raw_ostream &os) {
  os << "/-- The addresses of the symbols that the program refers to. -/\n";
  os << "structure Symbols where\n";
  llvm::StringMap<const Relocation *> symbols;
  for (const Instruction &inst : options.instructions) {
    if (!inst.relocation)
      continue;
    const Relocation &symbol = *inst.relocation;
    std::string field = symbolField(symbol);
    auto [known, added] = symbols.try_emplace(field, &symbol);
    const Relocation &other = *known->second;
    if (other.symbol != symbol.symbol || other.index != symbol.index ||
        other.got != symbol.got)
      return fail(module.getLoc(), "the symbols " + other.symbol + " and " +
                                       symbol.symbol + " have the Lean name " +
                                       field);
    if (added)
      os << "  /-- The address of "
         << (symbol.got ? "the entry in the global offset table of " : "")
         << symbolComment(symbol) << ". -/\n  " << field << " : BitVec 64\n";
  }
  os << "\n/-- The conditions under which a linker can write the values of the "
        "symbols\ninto the instructions of the program loaded at `base`. -/\n";
  os << "structure Linked (base : BitVec 64) (sym : Symbols) : Prop where\n";
  for (const Instruction &inst : options.instructions)
    if (inst.relocation)
      os << fits(*inst.relocation, linkedValue(*inst.relocation, inst.offset),
                 "  fits_" + llvm::utohexstr(inst.offset, true) + " : ", "\n");
  os << "\n/-- The instruction `w` at offset `o` of the program loaded at "
        "`base`, with the\nvalues of the symbols in its fields. -/\n";
  os << "def link (base : BitVec 64) (sym : Symbols) (o : BitVec 64) (w : "
     << windowType() << ") :\n    " << windowType() << " :=\n";
  for (const Instruction &inst : options.instructions)
    if (inst.relocation)
      os << "  if o = " << hexLiteral(inst.offset, 64) << " then "
         << linkedWindow(inst, linkedValue(*inst.relocation, inst.offset))
         << " else\n";
  os << "  w\n\n";
  return true;
}

/// Writes the listing of the program, `fetch`, `stepi`, and `run`, and the
/// lemmas of isakit_exec that give the instruction at each offset and the
/// root that `step` selects for each instruction.
bool Emitter::emitProgram(bool memory, llvm::raw_ostream &os) {
  // The functions in code quotes, joined as a list in prose.
  std::string functions;
  for (auto [i, name] : llvm::enumerate(options.symbols)) {
    if (i)
      functions += options.symbols.size() == 2       ? " and "
                   : i + 1 == options.symbols.size() ? ", and "
                                                     : ", ";
    functions += "`" + name + "`";
  }
  if (options.instructions.empty())
    return fail(module.getLoc(), "the program has no instructions");
  for (const Instruction &inst : options.instructions)
    if (inst.window.getBitWidth() != iface->window)
      return fail(module.getLoc(), "the instructions of the program need an "
                                   "instruction window of " +
                                       Twine(inst.window.getBitWidth()) +
                                       " bits");
  std::string pc = pcField();
  std::string window = windowType();
  os << "/-- The offset and the window of every instruction of " << functions;
  if (options.symbols.size() > 1)
    os << ",\nwith offsets from `" << options.symbols.front() << "`";
  os << ". -/\n";
  size_t count = options.instructions.size();
  bool divided = count > leafSize;
  std::string listType = "List (BitVec 64 × " + window + ")";
  if (!divided)
    os << "def program : " << listType << " := [\n";
  // The comments start two columns after the longest entry with its comma.
  auto entryOf = [](const Instruction &inst) {
    return "(" + hexLiteral(inst.offset, 64) + ", " +
           windowLiteral(inst.window) + ")";
  };
  size_t column = 0;
  for (const Instruction &inst : options.instructions)
    column = std::max(column, entryOf(inst).size() + 3);
  for (auto [i, inst] : llvm::enumerate(options.instructions)) {
    if (divided && i % leafSize == 0)
      os << (i ? "]\n\n" : "") << "def program_" << i / leafSize << " : "
         << listType << " := [\n";
    bool last = i + 1 == count || (divided && (i + 1) % leafSize == 0);
    std::string entry = entryOf(inst) + (last ? "" : ",");
    if (!inst.label.empty())
      os << "  -- " << inst.label << "\n";
    os << "  " << entry;
    if (!inst.comment.empty())
      os.indent(column - entry.size()) << "-- " << inst.comment;
    os << "\n";
  }
  os << "]\n\n";
  if (divided) {
    os << "def program : " << listType << " := List.flatten [";
    for (size_t i = 0; i * leafSize < count; ++i)
      os << (i % 8 ? " " : "\n  ") << "program_" << i
         << ((i + 1) * leafSize < count ? "," : "");
    os << "]\n\n";
  }
  // The instructions lie in `size` bytes from the first offset. The window of a
  // compressed instruction of RISC-V, whose lowest bits are not both set, holds
  // it in its low half.
  uint64_t start = options.instructions.front().offset;
  const Instruction &final = options.instructions.back();
  auto frontend = module->getAttrOfType<StringAttr>("isa.frontend");
  bool compressed = frontend && frontend.getValue() == "sail" &&
                    final.window.extractBitsAsZExtValue(2, 0) != 3;
  uint64_t size =
      final.offset + (compressed ? 2 : llvm::divideCeil(final.bits, 8)) - start;
  auto outside = [&](const std::string &offset) {
    return std::to_string(size) + " ≤ (" + offset + " - " +
           hexLiteral(start, 64) + ").toNat";
  };
  auto noneHeader = [&](const std::string &name) {
    return "theorem " + name + "_none {o : BitVec 64} (h : " + outside("o") +
           ") :\n    " + name + " o = none :=\n";
  };
  // The parts of the program from `first` to `end`, in the order of the signed
  // offsets, are divided by the first offset of the upper half.
  std::function<void(size_t, size_t, const std::string &)> emitFetch =
      [&](size_t first, size_t end, const std::string &name) {
        std::string header =
            "def " + name + " (o : BitVec 64) : Option (" + window + ") :=\n";
        if (end - first == 1) {
          std::string part = divided ? "program_" + std::to_string(first)
                                     : std::string("program");
          os << header << "  (" << part << ".find? (·.1 = o)).map (·.2)\n\n";
          os << noneHeader(name)
             << "  Isakit.find_none (first := " << hexLiteral(start, 64)
             << ") (size := " << size << ") (by decide +kernel) h\n\n";
          return;
        }
        size_t middle = first + (end - first) / 2;
        std::string prefix = name == "fetch" ? "fetch_node_" : name;
        emitFetch(first, middle, prefix + "0");
        emitFetch(middle, end, prefix + "1");
        if (name == "fetch")
          os << "/-- The instruction at offset `o` of the program. -/\n";
        os << header << "  if o.slt "
           << hexLiteral(options.instructions[middle * leafSize].offset, 64)
           << " then " << prefix << "0 o else " << prefix << "1 o\n\n";
        os << noneHeader(name) << "  by\n    unfold " << name
           << "\n    split\n    · exact " << prefix << "0_none h\n    · exact "
           << prefix << "1_none h\n\n";
      };
  if (!divided)
    os << "/-- The instruction at offset `o` of the program. -/\n";
  emitFetch(0, llvm::divideCeil(count, leafSize), "fetch");
  bool linked = llvm::any_of(options.instructions, [](const Instruction &inst) {
    return inst.relocation.has_value();
  });
  if (linked && !emitLink(os))
    return false;
  std::string params =
      linked ? "(base : BitVec 64) (sym : Symbols)" : "(base : BitVec 64)";
  std::string implicits =
      linked ? "{base : BitVec 64} {sym : Symbols}" : "{base : BitVec 64}";
  std::string args = linked ? "base sym" : "base";
  os << "/-- Runs the instruction at the " << pc
     << " of the program loaded at `base`. -/\n";
  os << "def stepi {E : Type} [Env E] " << params
     << " (s : State) (e : E) "
        ": Result E :=\n";
  os << "  match fetch (s." << pc << " - base) with\n";
  os << "  | none => { outcome := .Undecoded, state := s, env := e }\n";
  os << "  | some w => stepAdvance s e "
     << (linked ? "(link base sym (s." + pc + " - base) w)" : "w") << "\n\n";
  std::string payloads;
  for (size_t i = 0; i < iface->payloads.size(); ++i)
    payloads += ", _";
  os << "/-- Runs `n` instructions of the program loaded at `base`, stopping "
        "at the\nfirst that does not retire. -/\n";
  os << "def run {E : Type} [Env E] " << params
     << " : Nat → State → E → "
        "Result E\n";
  os << "  | 0, s, e => { outcome := .Retired, state := s, env := e }\n";
  os << "  | n + 1, s, e =>\n";
  os << "    match stepi " << args << " s e with\n";
  os << "    | ⟨.Retired, s', e'" << payloads << "⟩ => run " << args
     << " n s' e'\n";
  os << "    | r => r\n\n";
  os << "/-- Running `n + k` instructions runs `k` more after `n` that "
        "retire. -/\n";
  os << "theorem run_add {E : Type} [Env E] " << params
     << " (n k : Nat) "
        "(s : State)\n    (e : E) :\n";
  os << "    run " << args << " (n + k) s e =\n";
  os << "      match run " << args << " n s e with\n";
  os << "      | ⟨.Retired, s', e'" << payloads << "⟩ => run " << args
     << " k s' e'\n";
  os << "      | r => r := by\n";
  os << "  induction n generalizing s e with\n";
  os << "  | zero => simp only [Nat.zero_add, run]\n";
  os << "  | succ n ih =>\n";
  os << "    rw [Nat.add_right_comm]\n";
  os << "    simp only [run]\n";
  os << "    split\n";
  os << "    · exact ih _ _\n";
  os << "    · split\n";
  os << "      · exfalso\n";
  os << "        solve_by_elim\n";
  os << "      · rfl\n\n";
  os << "/-- A run that stops at an instruction that does not retire, such as "
        "one\noutside the program, gives the same result with more "
        "instructions. -/\n";
  os << "theorem run_mono {E : Type} [Env E] " << params
     << " (n k : Nat) "
        "(s : State)\n    (e : E) (h : (run "
     << args
     << " n s e).outcome ≠ .Retired) "
        ":\n";
  os << "    run " << args << " (n + k) s e = run " << args << " n s e := by\n";
  os << "  rw [run_add]\n";
  os << "  split\n";
  os << "  · next h' => simp [h'] at h\n";
  os << "  · rfl\n\n";
  os << "/-- An instruction outside the program does not retire and leaves the "
        "state. -/\n";
  os << "theorem stepi_exit {E : Type} [Env E] " << params
     << " (s : State) "
        "(e : E)\n    (h : fetch (s."
     << pc << " - base) = none) :\n";
  os << "    stepi " << args
     << " s e = { outcome := .Undecoded, state := s, env := e } "
        ":= by\n";
  os << "  simp only [stepi, h]\n\n";
  os << "/-- A run from an instruction outside the program stops there. -/\n";
  os << "theorem run_exit {E : Type} [Env E] " << params
     << " (n : Nat) "
        "(s : State)\n    (e : E) (h : fetch (s."
     << pc << " - base) = none) :\n";
  os << "    run " << args
     << " (n + 1) s e = { outcome := .Undecoded, state := s, "
        "env := e } := by\n";
  os << "  simp only [run, stepi, h]\n\n";
  if (memory) {
    os << "/-- The program loaded at `base` as code that runs one instruction. "
          "-/\n";
    os << "def code " << params << " : Isakit.Code State := fun x =>\n";
    os << "  match stepi " << args << " x.1 x.2 with\n";
    os << "  | ⟨.Retired, s, e" << payloads << "⟩ => some (s, e)\n";
    os << "  | _ => none\n\n";
    os << "/-- Instructions that retire are the start of a run of the code. "
          "-/\n";
    os << "theorem code_run " << implicits
       << " {n : Nat} {s s' : State}\n"
          "    {e e' : Isakit.MemEnv} {post : State × Isakit.MemEnv → Prop}";
    std::string values;
    for (auto [i, payload] : llvm::enumerate(iface->payloads)) {
      std::string value = "p" + std::to_string(i);
      os << "\n    {" << value << " : " << typeName(payload.second) << "}";
      values += ", " + value;
    }
    os << "\n    (h : run " << args << " n s e = ⟨.Retired, s', e'" << values
       << "⟩)\n    (h' : Isakit.Reaches (code " << args
       << ") post (s', e')) :\n";
    os << "    Isakit.Reaches (code " << args << ") post (s, e) := by\n";
    os << "  induction n generalizing s e with\n";
    os << "  | zero =>\n";
    os << "    simp only [run, Result.mk.injEq, true_and] at h\n";
    os << "    obtain ⟨rfl, rfl" << (values.empty() ? "" : ", -") << "⟩ := h\n";
    os << "    exact h'\n";
    os << "  | succ n ih =>\n";
    os << "    simp only [run] at h\n";
    os << "    split at h\n";
    os << "    · next h₁ => exact .step (by simp only [code, h₁]) (ih h)\n";
    os << "    · next h₁ => exact (h₁ _ _";
    for (size_t i = 0; i < iface->payloads.size(); ++i)
      os << " _";
    os << " h).elim\n\n";
    os << "/-- The code has no instruction outside the program. -/\n";
    os << "theorem code_none " << implicits
       << " {x : State × Isakit.MemEnv}\n"
          "    (h : "
       << outside("x.1." + pc + " - base") << ") : code " << args
       << " x = none := by\n";
    os << "  simp only [code, stepi, fetch_none h]\n\n";
  }
  os << "@[isakit_exec] theorem program_length : program.length = " << count
     << " := rfl\n\n";
  for (const Instruction &inst : options.instructions)
    os << "@[isakit_exec] theorem fetch_" << llvm::utohexstr(inst.offset, true)
       << " : fetch " << hexLiteral(inst.offset, 64) << " = some "
       << windowLiteral(inst.window) << " := by\n  isakit_decode\n\n";
  if (linked)
    for (const Instruction &inst : options.instructions) {
      std::string offset = llvm::utohexstr(inst.offset, true);
      os << "@[isakit_exec] theorem link_" << offset << " " << params << " :\n"
         << "    link base sym " << hexLiteral(inst.offset, 64) << " "
         << windowLiteral(inst.window) << " =\n      "
         << (inst.relocation ? linkedWindow(inst, linkedValue(*inst.relocation,
                                                              inst.offset))
                             : windowLiteral(inst.window))
         << " := by\n  isakit_decode\n\n";
    }
  // The root that step selects for each window, which is the first whose
  // encoding the window matches.
  llvm::StringSet<> seen;
  for (const Instruction &inst : options.instructions) {
    std::string digits = windowDigits(inst.window);
    std::string w = windowLiteral(inst.window);
    std::string binders;
    if (inst.relocation) {
      digits += "_linked";
      w = linkedWindow(inst, "v");
      binders =
          " (v : BitVec 64)" + fits(*inst.relocation, "v", " (fits : ", ")");
    }
    if (!seen.insert(digits).second)
      continue;
    std::string selected = "{ outcome := .Undecoded, state := s, env := e }";
    if (func::FuncOp func = decodedRoot(iface->roots, inst.window))
      selected = rootName(func) + " s e " + w;
    os << "@[isakit_exec] theorem step_" << digits
       << " {E : Type} [Env E] (s : State) (e : E)" << binders << " :\n";
    os << "    step s e " << w << " = " << selected
       << " := by\n  isakit_decode\n\n";
  }
  return !hadError;
}

LogicalResult Emitter::runState(llvm::raw_ostream &os) {
  if (failed(collect()))
    return failure();
  if (!iface->declared)
    return fail(module.getLoc(), "the configuration declares no state"),
           failure();
  os << "-- Generated by " << isakit::getVersion() << "\n\n";
  os << "import Isakit\n\n";
  os << "set_option linter.unusedVariables false\n\n";
  os << "namespace " << qualifiedIdentifier(options.ns) << "\n\n";
  for (ISA::EnumType enumType : enums)
    if (stateEnums.contains(enumType))
      emitEnum(enumType, os);
  emitState(os);
  os << "end " << qualifiedIdentifier(options.ns) << "\n";
  return failure(hadError);
}

LogicalResult Emitter::run(ModuleOp original, llvm::raw_ostream &os) {
  if (failed(collect()))
    return failure();
  for (func::FuncOp func : iface->roots)
    if (takesArguments(func)) {
      fail(func.getLoc(), "the Lean backend does not support the root " +
                              func.getSymName() + ", which takes arguments");
      return failure();
    }
  std::string body;
  for (func::FuncOp func : iface->roots) {
    out.clear();
    if (!emitFunction(func))
      return failure();
    body += out;
  }
  os << "-- Generated by " << isakit::getVersion() << "\n\n";
  os << "import Isakit\n";
  if (!options.state.empty())
    os << "import " << options.state << "\n";
  os << "\n";
  // Unrolled loops nest deeply, and values the model does not use stay in
  // it so that it follows the static IR.
  os << "set_option maxRecDepth 100000\n";
  os << "set_option linter.unusedVariables false\n\n";
  os << "namespace " << qualifiedIdentifier(options.ns) << "\n\n";
  if (!options.state.empty())
    os << "open " << options.state << "\n\n";
  emitDeclarations(os);
  os << "class Env (E : Type) where\n";
  for (const Method &m : methods) {
    os << "  " << m.name << " : E";
    if (m.kind == Method::Kind::Bits) {
      os << " → (n : Nat) → E × BitVec n\n";
      continue;
    }
    // The operands are named after the arguments of the callee, so that the
    // order of the value and the address of a setter is visible.
    llvm::StringSet<> used = {"E"};
    for (auto [i, t] : llvm::enumerate(m.operands)) {
      std::string name = i < m.operandNames.size() && !m.operandNames[i].empty()
                             ? identifier(m.operandNames[i])
                             : "";
      if (!name.empty() && used.insert(name).second)
        os << " → (" << name << " : " << typeName(t) << ")";
      else
        os << " → " << typeName(t);
    }
    if (m.kind == Method::Kind::Impdef) {
      os << " → " << typeName(m.results.front()) << "\n";
      continue;
    }
    os << " → E";
    if (m.results.size() == 1)
      os << " × " << typeName(m.results.front());
    else if (m.results.size() > 1) {
      os << " × (";
      for (auto [i, t] : llvm::enumerate(m.results))
        os << (i ? " × " : "") << typeName(t);
      os << ")";
    }
    os << "\n";
  }
  if (methods.empty())
    os << "  unit : Unit := ()\n";
  os << "\nstructure Result (E : Type) where\n";
  os << "  outcome : Outcome\n  state : State\n  env : E\n";
  for (auto &[name, type] : iface->payloads)
    os << "  " << identifier("payload_" + name.str()) << " : " << typeName(type)
       << " := Inhabited.default\n";
  os << "\n";
  os << body;
  emitStep(os);
  bool advance = emitStepAdvance(os);
  bool memory = emitMemoryEnv(os);
  if (!options.symbols.empty()) {
    if (!advance)
      return fail(module.getLoc(),
                  "a program needs stepAdvance, which this model does not "
                  "have"),
             failure();
    if (!emitProgram(memory, os))
      return failure();
  }
  if (options.tests && !emitTests(original, os))
    return failure();
  os << "end " << qualifiedIdentifier(options.ns) << "\n";
  return failure(hadError);
}

//===----------------------------------------------------------------------===//
// Checks
//===----------------------------------------------------------------------===//

/// Returns a bounded integer sign extended to the width of a field.
static RuntimeValue widen(const RuntimeValue &v, Type field) {
  if (v.getKind() != RuntimeValue::Kind::Bits || !llvm::isa<IntegerType>(field))
    return v;
  return RuntimeValue::bits(v.getBits().sext(field.getIntOrFloatBitWidth()));
}

std::string Emitter::valueLiteral(const RuntimeValue &v, Type type) {
  if (type.isInteger(1))
    return v.getBool() ? "true" : "false";
  if (llvm::isa<IntegerType>(type))
    return "(" + literal(v.getBits()) + ")";
  if (auto enumType = llvm::dyn_cast<ISA::EnumType>(type))
    return typeName(type) + "." +
           identifier(llvm::cast<StringAttr>(enumType.getLabels()[v.getLabel()])
                          .getValue());
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    std::string text = "(" + typeName(type) + ".mk";
    for (auto [e, field] : llvm::zip(v.getElements(), structType.getElements()))
      text += " " + valueLiteral(e, field.type);
    return text + ")";
  }
  auto array = llvm::cast<hw::ArrayType>(type);
  std::string text = "(Isakit.ofList [";
  for (auto [i, e] : llvm::enumerate(v.getElements()))
    text += (i ? ", " : "") + valueLiteral(e, array.getElementType());
  return text + "])";
}

void Emitter::encodeValue(const RuntimeValue &v, Type type,
                          SmallVectorImpl<std::string> &numbers) {
  switch (v.getKind()) {
  case RuntimeValue::Kind::Bool:
    numbers.push_back(v.getBool() ? "1" : "0");
    return;
  case RuntimeValue::Kind::Bits:
    numbers.push_back(natLiteral(v.getBits()));
    return;
  case RuntimeValue::Kind::Label:
    numbers.push_back(std::to_string(v.getLabel()));
    return;
  case RuntimeValue::Kind::Aggregate:
    if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
      for (auto [e, field] :
           llvm::zip(v.getElements(), structType.getElements()))
        encodeValue(e, field.type, numbers);
      return;
    }
    // An array encodes every index of its field, with zeros past its end
    // like the default elements of Isakit.ofList.
    {
      auto array = llvm::cast<hw::ArrayType>(type);
      for (const RuntimeValue &e : v.getElements())
        encodeValue(e, array.getElementType(), numbers);
      uint64_t all = uint64_t(1) << indexWidth(array.getNumElements());
      for (uint64_t i = array.getNumElements(); i < all; ++i)
        encodeValue(RuntimeValue(), array.getElementType(), numbers);
    }
    return;
  default:
    // The default of a type encodes as zeros.
    if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
      for (auto field : structType.getElements())
        encodeValue(RuntimeValue(), field.type, numbers);
      return;
    }
    if (auto array = llvm::dyn_cast<hw::ArrayType>(type)) {
      uint64_t all = uint64_t(1) << indexWidth(array.getNumElements());
      for (uint64_t i = 0; i < all; ++i)
        encodeValue(RuntimeValue(), array.getElementType(), numbers);
      return;
    }
    numbers.push_back("0");
    return;
  }
}

bool Emitter::emitTests(ModuleOp original, llvm::raw_ostream &os) {
  // Conversions of enumerations and structures for the tape.
  for (ISA::EnumType enumType : enums) {
    std::string name = typeName(enumType);
    os << "instance : Isakit.Encode " << name << " where\n";
    os << "  encode x := [x.ctorIdx]\n";
    os << "  decode\n    | n :: rest => ((#[";
    for (auto [i, label] : llvm::enumerate(enumType.getLabels()))
      os << (i ? ", " : "") << name << "."
         << identifier(llvm::cast<StringAttr>(label).getValue());
    os << "] : Array " << name << ")[n]?.getD Inhabited.default, rest)\n";
    os << "    | [] => (Inhabited.default, [])\n\n";
  }
  for (hw::StructType structType : structs) {
    std::string name = structNames[structType];
    os << "instance : Isakit.Encode " << name << " where\n";
    os << "  encode x := []";
    for (auto field : structType.getElements())
      os << " ++ Isakit.Encode.encode x." << identifier(field.name.getValue());
    os << "\n  decode l :=\n";
    SmallVector<std::string> parts;
    for (auto [i, field] : llvm::enumerate(structType.getElements())) {
      std::string part = "f" + std::to_string(i);
      parts.push_back(part);
      os << "    let (" << part
         << ", l) := Isakit.Encode.decode (α := " << typeName(field.type)
         << ") l\n";
    }
    os << "    (" << name << ".mk " << llvm::join(parts, " ") << ", l)\n\n";
  }
  os << "instance : Env Isakit.Tape where\n";
  for (const Method &m : methods) {
    os << "  " << m.name << " e";
    if (m.kind == Method::Kind::Bits) {
      os << " _ := (e, 0)\n";
      continue;
    }
    if (m.kind == Method::Kind::Choice) {
      os << " := (e, Inhabited.default)\n";
      continue;
    }
    if (m.kind == Method::Kind::Impdef) {
      os << " := e.impdef " << stringLiteral(m.choice) << "\n";
      continue;
    }
    std::string encoded = "[]";
    for (size_t i = 0; i < m.operands.size(); ++i) {
      os << " a" << i;
      encoded += " ++ Isakit.Encode.encode a" + std::to_string(i);
    }
    std::string record =
        "e.record " + stringLiteral(m.name) + " (" + encoded + ")";
    if (m.results.empty())
      os << " := " << record << "\n";
    else
      os << " := (" << record << ").answer\n";
  }
  os << "\n";

  // The roots and step for the tape, which the compiler specializes once for
  // all checks. The specialization covers every part of a model, so it has
  // no limit on heartbeats. The bodies name the model from the root, since
  // the namespace of the model may itself be named Checks.
  std::string ns = qualifiedIdentifier(options.ns);
  os << "namespace Checks\n\n";
  os << "set_option maxHeartbeats 0 in\n";
  os << "def step (s : State) (t : Isakit.Tape) (instr : " << windowType()
     << ") : Result Isakit.Tape :=\n  " << "_root_." << ns
     << ".step s t instr\n\n";
  for (func::FuncOp func : iface->roots) {
    bool encoded = takesInstruction(func);
    os << "set_option maxHeartbeats 0 in\n";
    os << "def " << identifier(func.getSymName())
       << " (s : State) (t : Isakit.Tape)"
       << (encoded ? " (enc : " + windowType() + ")" : "")
       << " : Result Isakit.Tape :=\n  _root_." << rootName(func) << " s t"
       << (encoded ? " enc" : "") << "\n\n";
  }
  os << "end Checks\n\n";

  std::mt19937_64 random(options.seed);
  EvaluatorOptions evaluatorOptions;
  Machine machine(original, evaluatorOptions, llvm::nulls(), err);
  SmallVector<func::FuncOp> functions;
  for (func::FuncOp root : iface->roots)
    if (auto func = original.lookupSymbol<func::FuncOp>(root.getSymName()))
      functions.push_back(func);
  if (functions.empty())
    return true;

  std::function<RuntimeValue(Type)> draw = [&](Type type) -> RuntimeValue {
    if (auto enumType = llvm::dyn_cast<ISA::EnumType>(type))
      return RuntimeValue::label(random() % enumType.getLabels().size());
    if (auto array = llvm::dyn_cast<hw::ArrayType>(type)) {
      Elements elements;
      for (size_t i = 0; i < array.getNumElements(); ++i)
        elements.push_back(draw(array.getElementType()));
      return RuntimeValue::aggregate(std::move(elements));
    }
    if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
      Elements elements;
      for (auto field : structType.getElements())
        elements.push_back(draw(field.type));
      return RuntimeValue::aggregate(std::move(elements));
    }
    unsigned width = type.getIntOrFloatBitWidth();
    APInt bits(width, 0);
    for (unsigned i = 0; i < width; ++i)
      if (random() & 1)
        bits.setBit(i);
    return width == 1 ? RuntimeValue::boolean(bits[0])
                      : RuntimeValue::bits(bits);
  };

  for (unsigned trial = 0; trial < options.tests; ++trial) {
    func::FuncOp func = functions[trial % functions.size()];
    SmallVector<RuntimeValue> args;
    APInt instruction(iface->window, 0);
    if (std::optional<Encoding> encoding = encodingOf(func))
      instruction = encoding->value;
    llvm::MapVector<StringRef, std::string> state;
    SmallVector<std::string> impdefs;
    for (unsigned i = 0; i < func.getNumArguments(); ++i) {
      Type type = func.getArgumentTypes()[i];
      RuntimeValue v = draw(type);
      if (auto range = func.getArgAttrOfType<ArrayAttr>(i, "isa.range")) {
        APInt lo = llvm::cast<isakit::ap::IntAttr>(range[0]).getValue();
        APInt hi = llvm::cast<isakit::ap::IntAttr>(range[1]).getValue();
        v = RuntimeValue::bits(
            isakit::ap::num::drawBetween(lo, hi, [&] { return random(); })
                .sextOrTrunc(type.getIntOrFloatBitWidth()));
      }
      args.push_back(v);
      StringRef name =
          func.getArgAttrOfType<StringAttr>(i, "isa.input").getValue();
      if (name.consume_front("encoding[")) {
        unsigned low = 0;
        name.drop_back().split(':').second.getAsInteger(10, low);
        APInt bits = v.getKind() == RuntimeValue::Kind::Bool
                         ? APInt(1, v.getBool())
                         : v.getBits();
        instruction.insertBits(bits, low);
      } else if (name.consume_front("impdef:")) {
        SmallVector<std::string> numbers;
        encodeValue(v, type, numbers);
        impdefs.push_back("(" + stringLiteral(name) + ", [" +
                          llvm::join(numbers, ", ") + "])");
      } else {
        const Place &place = iface->placeOf(name);
        std::string &field = state[place.field];
        if (!place.index) {
          field = valueLiteral(widen(v, iface->typeAt(place)),
                               iface->typeAt(place));
          continue;
        }
        if (field.empty())
          field = "(Isakit.ofList [])";
        field = "(Isakit.update " + field + " " + indexLiteral(place) + " " +
                valueLiteral(v, type) + ")";
      }
    }

    SmallVector<std::string> answers, log;
    machine.setCallHook(
        [&](StringRef callee, ArrayRef<RuntimeValue> values,
            Operation *op) -> std::optional<SmallVector<RuntimeValue>> {
          std::string method = methodFor(op);
          SmallVector<std::string> operands;
          for (auto [v, operand] : llvm::zip(values, op->getOperands()))
            encodeValue(v, operand.getType(), operands);
          log.push_back("(" + stringLiteral(method) + ", [" +
                        llvm::join(operands, ", ") + "])");
          SmallVector<RuntimeValue> results;
          for (Type t : op->getResultTypes()) {
            results.push_back(draw(t));
            encodeValue(results.back(), t, answers);
          }
          return results;
        });
    CallResult result = machine.call(func, args);
    if (result.outcome != Outcome::Exit || result.results.empty())
      return fail(func.getLoc(), "the residual function " + func.getSymName() +
                                     " did not return in a check");
    auto outcomeType = llvm::cast<ISA::EnumType>(func.getResultTypes()[0]);
    std::string outcome =
        llvm::cast<StringAttr>(
            outcomeType.getLabels()[result.results[0].getLabel()])
            .str();

    // The root runs through step when step decodes the instruction to it.
    std::string call = qualifiedIdentifier(options.ns) + ".Checks." +
                       identifier(func.getSymName()) + " s t";
    if (takesInstruction(func)) {
      call += " " + literal(instruction);
      for (func::FuncOp other : iface->roots) {
        std::optional<Encoding> encoding = encodingOf(other);
        if (!encoding || !encoding->matches(instruction))
          continue;
        if (other.getSymName() == func.getSymName())
          call = qualifiedIdentifier(options.ns) + ".Checks.step s t " +
                 literal(instruction);
        break;
      }
    }

    SmallVector<std::string> checks{"r.outcome == Outcome." +
                                    identifier(outcome)};
    for (unsigned i = 1; i < func.getNumResults(); ++i) {
      const RuntimeValue &v = result.results[i];
      if (v.isUnspecified())
        continue;
      Type type = func.getResultTypes()[i];
      StringRef name =
          func.getResultAttrOfType<StringAttr>(i, "isa.output").getValue();
      // A structure with an array field has no equality and is compared
      // through its encoding.
      auto equals = [&](const std::string &actual, const RuntimeValue &value,
                        Type t) {
        auto structType = llvm::dyn_cast<hw::StructType>(t);
        if (!structType || !llvm::any_of(structType.getElements(), [](auto f) {
              return llvm::isa<hw::ArrayType>(f.type);
            }))
          return actual + " == " + valueLiteral(value, t);
        SmallVector<std::string> numbers;
        encodeValue(value, t, numbers);
        return "Isakit.Encode.encode " + actual + " == [" +
               llvm::join(numbers, ", ") + "]";
      };
      if (name.consume_front("payload:")) {
        if (outcome == ("Exception_" + name).str())
          checks.push_back(
              equals("r." + identifier("payload_" + name.str()), v, type));
        continue;
      }
      const Place &place = iface->placeOf(name);
      if (place.index) {
        checks.push_back("r.state." + place.field + " " + indexLiteral(place) +
                         " == " + valueLiteral(v, type));
      } else if (auto array = llvm::dyn_cast<hw::ArrayType>(type)) {
        std::string list = "[";
        for (auto [k, e] : llvm::enumerate(v.getElements()))
          list += (k ? ", " : "") + valueLiteral(e, array.getElementType());
        checks.push_back("Isakit.agrees r.state." + place.field + " " + list +
                         "]");
      } else {
        checks.push_back(equals("r.state." + place.field,
                                widen(v, iface->typeAt(place)),
                                iface->typeAt(place)));
      }
    }
    checks.push_back("r.env.log == #[" + llvm::join(log, ", ") + "]");

    os << "#guard\n";
    std::string fieldsText;
    for (auto &[field, value] : state)
      fieldsText +=
          (fieldsText.empty() ? " with " : ", ") + field.str() + " := " + value;
    if (fieldsText.empty())
      os << "  let s : State := Inhabited.default\n";
    else
      os << "  let s : State := { (Inhabited.default : State)" << fieldsText
         << " }\n";
    os << "  let t : Isakit.Tape := { answers := [" << llvm::join(answers, ", ")
       << "], impdefs := [" << llvm::join(impdefs, ", ") << "] }\n";
    os << "  let r := " << call << "\n";
    os << "  " << llvm::join(checks, " &&\n    ") << "\n\n";
  }
  return !hadError;
}

LogicalResult isakit::lean::emit(ModuleOp prepared, ModuleOp original,
                                 const EmitOptions &options,
                                 llvm::raw_ostream &os,
                                 llvm::raw_ostream &err) {
  return Emitter(prepared, options, err).run(original, os);
}

LogicalResult isakit::lean::emitState(ModuleOp module,
                                      const EmitOptions &options,
                                      llvm::raw_ostream &os,
                                      llvm::raw_ostream &err) {
  return Emitter(module, options, err).runState(os);
}
