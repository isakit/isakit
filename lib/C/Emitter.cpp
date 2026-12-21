//===- Emitter.cpp - C models of the static IR ----------------------------===//
//
// The emitter writes a header and a source file for a module of residual
// functions. The header declares the types of the residual code, the
// processor state, the outcomes, the cuts that a runtime implements, and the
// roots. The source defines each root as a function that reads its inputs
// from the state, runs its control flow with labels and gotos, and writes
// its outputs back to the state, and defines step, which decodes an
// instruction with a decision tree over the encodings of the roots. The
// checks run the residual functions with the interpreter and compare the
// compiled roots with their results.
//
//===----------------------------------------------------------------------===//

#include "isakit/C/Emitter.h"
#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Model/Model.h"
#include "isakit/Specialize/Evaluator.h"

#include "circt/Dialect/Comb/CombOps.h"
#include "circt/Dialect/HW/HWOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/RegionGraphTraits.h"
#include "mlir/Interfaces/ControlFlowInterfaces.h"
#include "llvm/ADT/BitVector.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/PostOrderIterator.h"
#include "llvm/ADT/StringSet.h"

#include <map>
#include <random>
#include <set>
#include <tuple>

using namespace mlir;
using namespace isakit::spec;
using namespace isakit::model;
namespace ISA = isakit::isa;
namespace comb = circt::comb;
namespace hw = circt::hw;
using isakit::c::EmitOptions;
using isakit::c::Files;
using llvm::APInt;

namespace {

bool isReserved(StringRef s) {
  static const llvm::StringSet<> words = {"alignas",
                                          "alignof",
                                          "auto",
                                          "bool",
                                          "break",
                                          "case",
                                          "char",
                                          "const",
                                          "constexpr",
                                          "continue",
                                          "default",
                                          "do",
                                          "double",
                                          "else",
                                          "enum",
                                          "extern",
                                          "false",
                                          "float",
                                          "for",
                                          "goto",
                                          "if",
                                          "inline",
                                          "int",
                                          "long",
                                          "nullptr",
                                          "register",
                                          "restrict",
                                          "return",
                                          "short",
                                          "signed",
                                          "sizeof",
                                          "static",
                                          "static_assert",
                                          "struct",
                                          "switch",
                                          "thread_local",
                                          "true",
                                          "typedef",
                                          "typeof",
                                          "typeof_unqual",
                                          "union",
                                          "unsigned",
                                          "void",
                                          "volatile",
                                          "while",
                                          "_Alignas",
                                          "_Alignof",
                                          "_Atomic",
                                          "_BitInt",
                                          "_Bool",
                                          "_Complex",
                                          "_Generic",
                                          "_Imaginary",
                                          "_Noreturn",
                                          "_Static_assert",
                                          "_Thread_local",
                                          "linux",
                                          "unix",
                                          "errno",
                                          "NULL",
                                          "EOF",
                                          "stdin",
                                          "stdout",
                                          "stderr"};
  return words.contains(s);
}

/// Returns a C identifier for a name.
std::string identifier(StringRef name) {
  std::string result;
  for (char c : name)
    result += llvm::isAlnum(c) || c == '_' ? c : '_';
  if (result.empty() || llvm::isDigit(result.front()))
    result = "f" + result;
  if (isReserved(result))
    result += "_";
  return result;
}

/// Returns a C string literal.
std::string stringLiteral(StringRef text) {
  std::string result = "\"";
  for (char c : text) {
    if (c == '"' || c == '\\')
      result += '\\';
    result += c;
  }
  return result + "\"";
}

/// Returns the number of elements of the C array that holds an array of
/// `length` elements, which every index of its index width addresses.
uint64_t paddedLength(uint64_t length) {
  return uint64_t(1) << indexWidth(length);
}

/// Returns the number of 64-bit words that encode an integer of a width.
unsigned wordsOf(unsigned width) { return (width + 63) / 64; }

/// Returns the number of 64-bit words that encode a value of a type.
uint64_t wordsOf(Type type) {
  if (auto integer = llvm::dyn_cast<IntegerType>(type))
    return wordsOf(integer.getWidth());
  if (auto array = llvm::dyn_cast<hw::ArrayType>(type))
    return array.getNumElements() * wordsOf(array.getElementType());
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    uint64_t words = 0;
    for (auto field : structType.getElements())
      words += wordsOf(field.type);
    return words;
  }
  return 1;
}

/// An abstract operation that the runtime implements.
struct Cut {
  std::string name;
  SmallVector<Type> operands;
  SmallVector<Type> results;
};

class Emitter {
public:
  Emitter(ModuleOp module, const EmitOptions &options, llvm::raw_ostream &err)
      : module(module), options(options), err(err) {}

  LogicalResult run(Files &files);

private:
  ModuleOp module;
  const EmitOptions &options;
  llvm::raw_ostream &err;
  bool hadError = false;

  std::set<unsigned> widths;
  /// The widths of the operands and the result of each carry-less product.
  std::set<std::tuple<unsigned, unsigned, unsigned>> clmuls;
  SmallVector<ISA::EnumType> enums;
  llvm::StringMap<ISA::EnumType> enumsByName;
  llvm::StringSet<> labelNames;
  /// Structures and arrays, each after the types of its elements.
  SmallVector<Type> aggregates;
  DenseMap<Type, std::string> aggregateNames;
  std::optional<Interface> iface;
  llvm::StringMap<unsigned> outcomeIndex;
  std::vector<Cut> cuts;
  std::map<std::string, size_t> cutsByName;
  llvm::MapVector<StringRef, Type> impdefs;

  // The function being emitted.
  DenseMap<Value, std::string> names;
  DenseMap<Block *, unsigned> blockIds;
  /// The arrays that the function updates in place, by the values that stand
  /// for them, with the field of the state that holds them.
  DenseMap<Value, std::string> inPlace;
  unsigned counter = 0;
  std::string decls;
  std::string body;
  func::FuncOp current;
  /// The fields of the structures of arguments and results of each root that
  /// takes arguments, by the name of the input or output each holds.
  DenseMap<Operation *, llvm::StringMap<std::string>> leafFields;

  bool fail(Location loc, const Twine &message);
  void registerType(Type type);
  std::string typeName(Type type);
  std::string labelName(ISA::EnumType type, unsigned index);
  std::string labelValue(ISA::EnumType type, StringRef label);
  bool addCut(ISA::CutOp cut);
  LogicalResult collect();
  std::string rootName(func::FuncOp func);
  std::string rootSignature(func::FuncOp func);
  std::string leafField(func::FuncOp func, StringRef name);
  std::string cutResultType(const Cut &cut);
  std::string cutSignature(const Cut &cut);

  std::string literal(const APInt &v);
  std::string signedView(const std::string &x, unsigned width);
  std::string convert(const std::string &x, Type from, Type to);
  std::string defaultValue(Type type);
  std::string aggregateLiteral(Attribute attr, Type type);
  std::string operand(Value v);
  unsigned width(Value v) { return v.getType().getIntOrFloatBitWidth(); }
  /// Returns the name of the helper of a carry-less product.
  static std::string
  clmulName(const std::tuple<unsigned, unsigned, unsigned> &key) {
    auto [m, n, w] = key;
    return "isakit_clmul_" + std::to_string(m) + "_" + std::to_string(n) + "_" +
           std::to_string(w);
  }
  std::string define(Value v);
  void line(const Twine &text) { body += text.str() + "\n"; }
  std::optional<std::string> expression(Operation &op);
  bool emitOp(Operation &op);
  void emitJump(Block *dest, OperandRange args, StringRef indent);
  bool emitReturn(func::ReturnOp op);
  bool emitFunction(func::FuncOp func, std::string &out);
  bool updatesInPlace(func::FuncOp func, BlockArgument input,
                      SmallPtrSetImpl<Value> &versions);
  void findInPlace(func::FuncOp func);
  std::string inputExpression(func::FuncOp func, unsigned i);

  void emitHeader(llvm::raw_ostream &os);
  void emitState(llvm::raw_ostream &os);
  /// Returns the C type of the instruction window that the roots take.
  std::string windowType() const {
    return iface->window == 32 ? "uint32_t"
                               : "isakit_b" + std::to_string(iface->window);
  }
  void emitDecode(ArrayRef<std::pair<func::FuncOp, Encoding>> roots,
                  ArrayRef<unsigned> set, const llvm::BitVector &known,
                  unsigned indent, llvm::raw_ostream &os);
  void emitDecodeTable(ArrayRef<std::pair<func::FuncOp, Encoding>> roots,
                       llvm::raw_ostream &os);
  void emitStep(llvm::raw_ostream &os);

  void encodeWords(const RuntimeValue &v, Type type,
                   SmallVectorImpl<uint64_t> &words);
  std::string valueLiteral(const RuntimeValue &v, Type type);
  std::string coderName(Type type);
  void emitCoders(llvm::raw_ostream &os);
  bool emitChecks(llvm::raw_ostream &os);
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
    err << "c error: " << message << "\n";
  }
  hadError = true;
  return false;
}

//===----------------------------------------------------------------------===//
// Types and names
//===----------------------------------------------------------------------===//

void Emitter::registerType(Type type) {
  if (auto integer = llvm::dyn_cast<IntegerType>(type)) {
    widths.insert(integer.getWidth());
    return;
  }
  if (auto enumType = llvm::dyn_cast<ISA::EnumType>(type)) {
    StringRef name = enumType.getName().getValue();
    if (name == "Outcome")
      return;
    auto it = enumsByName.find(name);
    if (it != enumsByName.end()) {
      if (it->second != enumType)
        fail(module.getLoc(), "two enumerations are named " + name);
      return;
    }
    enumsByName[name] = enumType;
    enums.push_back(enumType);
    for (unsigned i = 0; i < enumType.getLabels().size(); ++i)
      if (!labelNames.insert(labelName(enumType, i)).second)
        fail(module.getLoc(), "the label " + labelName(enumType, i) +
                                  " names labels of two enumerations");
    return;
  }
  if (aggregateNames.count(type))
    return;
  if (auto array = llvm::dyn_cast<hw::ArrayType>(type)) {
    registerType(array.getElementType());
    aggregateNames[type] = "isakit_A" + std::to_string(aggregates.size());
    aggregates.push_back(type);
    return;
  }
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    for (auto field : structType.getElements())
      registerType(field.type);
    aggregateNames[type] = "isakit_S" + std::to_string(aggregates.size());
    aggregates.push_back(type);
    return;
  }
  std::string text;
  llvm::raw_string_ostream os(text);
  os << type;
  fail(module.getLoc(), "unsupported type " + text + " in a residual function");
}

std::string Emitter::typeName(Type type) {
  if (auto integer = llvm::dyn_cast<IntegerType>(type))
    return "isakit_b" + std::to_string(integer.getWidth());
  if (auto enumType = llvm::dyn_cast<ISA::EnumType>(type))
    return enumType.getName().getValue() == "Outcome"
               ? "isakit_outcome"
               : "isakit_e_" + identifier(enumType.getName().getValue());
  auto it = aggregateNames.find(type);
  if (it != aggregateNames.end())
    return it->second;
  std::string text;
  llvm::raw_string_ostream os(text);
  os << type;
  fail(module.getLoc(), "unsupported type " + text + " in a residual function");
  return "void";
}

/// Returns the name of the constant of a label. Labels of the specification
/// usually start with the name of their enumeration, which is added when
/// they do not.
std::string Emitter::labelName(ISA::EnumType type, unsigned index) {
  StringRef name = type.getName().getValue();
  StringRef label = llvm::cast<StringAttr>(type.getLabels()[index]).getValue();
  if (name == "Outcome")
    return "ISAKIT_OUTCOME_" + identifier(label);
  if (label.starts_with((name + "_").str()))
    return "ISAKIT_" + identifier(label);
  return "ISAKIT_" + identifier(name) + "_" + identifier(label);
}

std::string Emitter::labelValue(ISA::EnumType type, StringRef label) {
  std::optional<unsigned> index = type.getLabelIndex(label);
  if (!index) {
    fail(module.getLoc(), "the label " + label + " is not a label of " +
                              type.getName().getValue());
    return "0";
  }
  return labelName(type, *index);
}

/// Returns the type that holds the values of two types that differ only in
/// the widths of bounded integers, which takes the wider of each, or null
/// when they differ otherwise.
static Type mergeTypes(Type a, Type b) {
  if (a == b)
    return a;
  auto ia = llvm::dyn_cast<IntegerType>(a);
  auto ib = llvm::dyn_cast<IntegerType>(b);
  if (ia && ib)
    return ia.getWidth() > 1 && ib.getWidth() > 1
               ? (ia.getWidth() > ib.getWidth() ? a : b)
               : Type();
  auto sa = llvm::dyn_cast<hw::StructType>(a);
  auto sb = llvm::dyn_cast<hw::StructType>(b);
  if (!sa || !sb || sa.getElements().size() != sb.getElements().size())
    return {};
  SmallVector<hw::StructType::FieldInfo> fields;
  for (auto [fa, fb] : llvm::zip(sa.getElements(), sb.getElements())) {
    if (fa.name != fb.name)
      return {};
    Type merged = mergeTypes(fa.type, fb.type);
    if (!merged)
      return {};
    fields.push_back({fa.name, merged});
  }
  return hw::StructType::get(a.getContext(), fields);
}

bool Emitter::addCut(ISA::CutOp op) {
  Cut cut{cutName(op), SmallVector<Type>(op.getArgs().getTypes()),
          SmallVector<Type>(op.getResultTypes())};
  auto [it, inserted] = cutsByName.insert({cut.name, cuts.size()});
  if (inserted) {
    cuts.push_back(std::move(cut));
    return true;
  }
  Cut &other = cuts[it->second];
  auto merge = [&](SmallVector<Type> &into, ArrayRef<Type> from) {
    if (into.size() != from.size())
      return false;
    for (auto [i, t] : llvm::enumerate(from)) {
      Type merged = mergeTypes(into[i], t);
      if (!merged)
        return false;
      into[i] = merged;
    }
    return true;
  };
  if (!merge(other.operands, cut.operands) ||
      !merge(other.results, cut.results))
    return fail(op.getLoc(), "the cut " + cut.name +
                                 " has different types in different roots");
  return true;
}

/// Returns the conversion of a value between types that mergeTypes relates.
/// Bounded integers are sign extended or truncated.
std::string Emitter::convert(const std::string &x, Type from, Type to) {
  if (from == to)
    return x;
  if (llvm::isa<IntegerType>(from)) {
    unsigned wf = from.getIntOrFloatBitWidth();
    unsigned wt = to.getIntOrFloatBitWidth();
    return "((" + typeName(to) + ")" + (wt > wf ? signedView(x, wf) : x) + ")";
  }
  auto sf = llvm::cast<hw::StructType>(from);
  auto st = llvm::cast<hw::StructType>(to);
  std::string text = "((" + typeName(to) + "){";
  for (auto [i, pair] :
       llvm::enumerate(llvm::zip(sf.getElements(), st.getElements()))) {
    auto [ff, ft] = pair;
    text += (i ? ", " : " ") +
            convert(x + "." + identifier(ff.name.getValue()), ff.type, ft.type);
  }
  return text + " })";
}

LogicalResult Emitter::collect() {
  for (auto func : module.getOps<func::FuncOp>()) {
    func.walk([&](Operation *op) {
      for (Type t : op->getResultTypes())
        registerType(t);
      for (Type t : op->getOperandTypes())
        registerType(t);
      for (Region &region : op->getRegions())
        for (Block &block : region)
          for (Type t : block.getArgumentTypes())
            registerType(t);
      if (auto cut = dyn_cast<ISA::CutOp>(op))
        addCut(cut);
    });
    for (Type t : func.getArgumentTypes())
      registerType(t);
    for (Type t : func.getResultTypes())
      registerType(t);
    for (unsigned i = 0; i < func.getNumArguments(); ++i) {
      auto name = func.getArgAttrOfType<StringAttr>(i, "isa.input");
      if (!name || !name.getValue().starts_with("impdef:"))
        continue;
      StringRef impdef = name.getValue().drop_front(strlen("impdef:"));
      auto [it, inserted] =
          impdefs.insert({impdef, func.getArgumentTypes()[i]});
      if (!inserted && it->second != func.getArgumentTypes()[i])
        fail(func.getLoc(), "the implementation choice " + impdef +
                                " has different types in different roots");
    }
    if (func.getBody().empty())
      fail(func.getLoc(),
           "the residual function " + func.getSymName() + " has no body");
  }
  for (const Cut &cut : cuts) {
    for (Type t : cut.operands)
      registerType(t);
    for (Type t : cut.results)
      registerType(t);
  }
  if (hadError)
    return failure();
  Naming naming{identifier, [](StringRef access, StringRef name) {
                  return access.empty() &&
                         (name == "impdef" || name == "payload");
                }};
  FailureOr<Interface> collected =
      Interface::get(module, naming, [&](Location loc, const Twine &message) {
        fail(loc, message);
      });
  if (failed(collected))
    return failure();
  iface = std::move(*collected);
  if (iface->window != 32)
    widths.insert(iface->window);
  // Arrays of the state whose elements the roots access one at a time have
  // types of their own.
  for (const StateField &field : iface->fields)
    registerType(field.type);
  for (auto [i, label] : llvm::enumerate(iface->outcomes))
    outcomeIndex[label] = i;
  llvm::StringSet<> roots;
  for (func::FuncOp func : iface->roots)
    if (!roots.insert(identifier(func.getSymName())).second)
      return fail(func.getLoc(),
                  "two roots are named " + identifier(func.getSymName())),
             failure();
  return failure(hadError);
}

std::string Emitter::rootName(func::FuncOp func) {
  return "isakit_root_" + identifier(func.getSymName());
}

/// Returns the field of the structure of arguments or results of a root that
/// holds a leaf, named after its path and unique in its structure.
std::string Emitter::leafField(func::FuncOp func, StringRef name) {
  auto [it, inserted] = leafFields.try_emplace(func.getOperation());
  llvm::StringMap<std::string> &fields = it->second;
  if (inserted) {
    llvm::StringSet<> arguments, results;
    auto add = [&](StringRef leaf, llvm::StringSet<> &used) {
      StringRef path = leaf;
      path.consume_front("argument:");
      path.consume_front("result:");
      std::string base = leaf == "result" ? "value" : identifier(path);
      std::string unique = base;
      for (unsigned k = 1; used.contains(unique); ++k)
        unique = base + "_" + std::to_string(k);
      used.insert(unique);
      fields[leaf] = unique;
    };
    for (unsigned i = 0; i < func.getNumArguments(); ++i) {
      StringRef input =
          func.getArgAttrOfType<StringAttr>(i, "isa.input").getValue();
      if (input.starts_with("argument:"))
        add(input, arguments);
    }
    for (unsigned i = 0; i < func.getNumResults(); ++i) {
      StringRef output =
          func.getResultAttrOfType<StringAttr>(i, "isa.output").getValue();
      if (output == "result" || output.starts_with("result:"))
        add(output, results);
    }
  }
  return fields.lookup(name);
}

/// Returns the signature of a root.
std::string Emitter::rootSignature(func::FuncOp func) {
  std::string name = rootName(func);
  if (takesArguments(func))
    return "isakit_outcome " + name + "(struct isakit_state *s, const struct " +
           name + "_args *a, struct " + name + "_result *r)";
  return "isakit_outcome " + name + "(struct isakit_state *s, " +
         windowType() + " instr)";
}

/// Returns the type of the result of a cut. A cut with several results
/// returns a structure with the fields r0, r1, and so on.
std::string Emitter::cutResultType(const Cut &cut) {
  if (cut.results.empty())
    return "void";
  if (cut.results.size() == 1)
    return typeName(cut.results[0]);
  return "struct isakit_result_" + identifier(cut.name);
}

/// Returns the declaration of the function of a cut, whose first argument is
/// the state and whose other arguments are named a0, a1, and so on.
std::string Emitter::cutSignature(const Cut &cut) {
  std::string text = cutResultType(cut) + " isakit_cut_" +
                     identifier(cut.name) + "(struct isakit_state *s";
  for (auto [i, type] : llvm::enumerate(cut.operands))
    text += ", " + typeName(type) + " a" + std::to_string(i);
  return text + ")";
}

//===----------------------------------------------------------------------===//
// Expressions
//===----------------------------------------------------------------------===//

std::string Emitter::literal(const APInt &v) {
  unsigned w = v.getBitWidth();
  std::string type = "isakit_b" + std::to_string(w);
  if (v.isZero())
    return "((" + type + ")0)";
  std::string digits = llvm::toString(v, 16, /*Signed=*/false);
  return "((" + type + ")0x" + digits + (w <= 64 ? "ULL" : "uwb") + ")";
}

/// Returns the value of a bitvector read as a two's complement integer. A
/// signed bit-precise integer has at least two bits, so a single bit becomes
/// an int.
std::string Emitter::signedView(const std::string &x, unsigned width) {
  if (width == 1)
    return "(-(int)" + x + ")";
  return "((signed _BitInt(" + std::to_string(width) + "))" + x + ")";
}

std::string Emitter::defaultValue(Type type) {
  return "((" + typeName(type) + "){0})";
}

std::string Emitter::aggregateLiteral(Attribute attr, Type type) {
  if (auto integer = llvm::dyn_cast<IntegerAttr>(attr)) {
    if (!llvm::isa<IntegerType>(type)) {
      fail(module.getLoc(), "unsupported aggregate constant");
      return "0";
    }
    return literal(integer.getValue());
  }
  auto elements = llvm::dyn_cast<ArrayAttr>(attr);
  if (!elements) {
    fail(module.getLoc(), "unsupported aggregate constant");
    return "0";
  }
  std::string text = "((" + typeName(type) + "){";
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    for (auto [i, e] : llvm::enumerate(elements))
      text += (i ? ", " : " ") +
              aggregateLiteral(e, structType.getElements()[i].type);
    return text + " })";
  }
  auto array = llvm::cast<hw::ArrayType>(type);
  // The first element of the attribute has the highest index.
  text += "{";
  for (size_t i = 0; i < elements.size(); ++i)
    text +=
        (i ? ", " : " ") + aggregateLiteral(elements[elements.size() - 1 - i],
                                            array.getElementType());
  return text + " }})";
}

std::string Emitter::operand(Value v) {
  auto it = names.find(v);
  if (it == names.end()) {
    fail(current.getLoc(), "a value is used before its definition");
    return "0";
  }
  return it->second;
}

/// Names a value and declares it at the top of the function.
std::string Emitter::define(Value v) {
  std::string name = "v" + std::to_string(counter++);
  names[v] = name;
  decls += "  " + typeName(v.getType()) + " " + name + ";\n";
  return name;
}

/// Returns the expression of an operation with one result.
std::optional<std::string> Emitter::expression(Operation &op) {
  auto x = [&](unsigned i) { return operand(op.getOperand(i)); };
  Type resultType = op.getResult(0).getType();
  auto cast = [&](const std::string &e) {
    return "((" + typeName(resultType) + ")(" + e + "))";
  };
  auto join = [&](StringRef sym) {
    std::string text = "(";
    for (auto [i, v] : llvm::enumerate(op.getOperands()))
      text += (i ? " " + sym.str() + " " : "") + operand(v);
    return text + ")";
  };
  auto constantOf = [](Value v) -> std::optional<APInt> {
    if (auto c = v.getDefiningOp<hw::ConstantOp>())
      return c.getValue();
    return std::nullopt;
  };

  if (auto clmul = dyn_cast<ISA::ClmulOp>(op)) {
    std::tuple<unsigned, unsigned, unsigned> key = {
        width(clmul.getLhs()), width(clmul.getRhs()), width(clmul)};
    clmuls.insert(key);
    return clmulName(key) + "(" + x(0) + ", " + x(1) + ")";
  }
  if (isa<comb::AddOp>(op))
    return join("+");
  if (isa<comb::MulOp>(op))
    return join("*");
  if (isa<comb::AndOp, arith::AndIOp>(op))
    return join("&");
  if (isa<comb::OrOp, arith::OrIOp>(op))
    return join("|");
  if (isa<comb::XorOp, arith::XOrIOp>(op))
    return join("^");
  if (isa<comb::SubOp>(op))
    return "(" + x(0) + " - " + x(1) + ")";
  if (isa<comb::ShlOp, comb::ShrUOp, comb::ShrSOp>(op)) {
    unsigned w = width(op.getResult(0));
    std::string a = x(0), b = x(1), ws = std::to_string(w);
    std::optional<APInt> amount = constantOf(op.getOperand(1));
    bool large = amount && amount->uge(w);
    if (isa<comb::ShrSOp>(op)) {
      if (w == 1)
        return a;
      std::string shift =
          large    ? ws + " - 1"
          : amount ? b
                   : "(" + b + " >= " + ws + " ? " + ws + " - 1 : " + b + ")";
      return cast(signedView(a, w) + " >> " + shift);
    }
    std::string sym = isa<comb::ShlOp>(op) ? " << " : " >> ";
    if (large)
      return defaultValue(resultType);
    if (amount)
      return "(" + a + sym + b + ")";
    return "(" + b + " >= " + ws + " ? " + defaultValue(resultType) + " : " +
           cast(a + sym + b) + ")";
  }
  if (isa<comb::DivUOp, comb::ModUOp>(op)) {
    std::string sym = isa<comb::DivUOp>(op) ? " / " : " % ";
    return "(" + x(1) + " == 0 ? " + defaultValue(resultType) + " : " +
           cast(x(0) + sym + x(1)) + ")";
  }
  if (isa<comb::DivSOp, comb::ModSOp>(op)) {
    unsigned w = width(op.getResult(0));
    bool div = isa<comb::DivSOp>(op);
    std::string a = x(0), b = x(1), zero = defaultValue(resultType);
    if (w == 1)
      return div ? "(" + b + " ? " + a + " : " + zero + ")" : zero;
    // The quotient of the smallest value by -1 overflows and wraps.
    std::string minusOne =
        "(" + b + " == " + literal(APInt::getAllOnes(w)) + ")";
    std::string onMinusOne = div ? cast("0 - " + a) : zero;
    return "(" + b + " == 0 ? " + zero + " : " + minusOne + " ? " + onMinusOne +
           " : " +
           cast(signedView(a, w) + (div ? " / " : " % ") + signedView(b, w)) +
           ")";
  }
  auto compare = [&](StringRef sym, bool isSigned) -> std::string {
    std::string a = x(0), b = x(1);
    if (isSigned) {
      a = signedView(a, width(op.getOperand(0)));
      b = signedView(b, width(op.getOperand(1)));
    }
    return "((isakit_b1)(" + a + " " + sym.str() + " " + b + "))";
  };
  if (auto cmp = dyn_cast<comb::ICmpOp>(op)) {
    using P = comb::ICmpPredicate;
    switch (cmp.getPredicate()) {
    case P::eq:
    case P::ceq:
    case P::weq:
      return compare("==", false);
    case P::ne:
    case P::cne:
    case P::wne:
      return compare("!=", false);
    case P::ult:
      return compare("<", false);
    case P::ule:
      return compare("<=", false);
    case P::ugt:
      return compare(">", false);
    case P::uge:
      return compare(">=", false);
    case P::slt:
      return compare("<", true);
    case P::sle:
      return compare("<=", true);
    case P::sgt:
      return compare(">", true);
    case P::sge:
      return compare(">=", true);
    }
  }
  if (auto cmp = dyn_cast<arith::CmpIOp>(op)) {
    if (!llvm::isa<IntegerType>(cmp.getLhs().getType()))
      return std::nullopt;
    using P = arith::CmpIPredicate;
    switch (cmp.getPredicate()) {
    case P::eq:
      return compare("==", false);
    case P::ne:
      return compare("!=", false);
    case P::ult:
      return compare("<", false);
    case P::ule:
      return compare("<=", false);
    case P::ugt:
      return compare(">", false);
    case P::uge:
      return compare(">=", false);
    case P::slt:
      return compare("<", true);
    case P::sle:
      return compare("<=", true);
    case P::sgt:
      return compare(">", true);
    case P::sge:
      return compare(">=", true);
    }
  }
  if (auto extract = dyn_cast<comb::ExtractOp>(op)) {
    unsigned low = extract.getLowBit();
    if (low == 0 && width(extract.getInput()) == width(extract))
      return x(0);
    return cast(low ? "(" + x(0) + " >> " + std::to_string(low) + ")" : x(0));
  }
  if (auto concat = dyn_cast<comb::ConcatOp>(op)) {
    unsigned shift = width(concat);
    std::string text = "(";
    for (auto [i, v] : llvm::enumerate(concat.getInputs())) {
      shift -= width(v);
      std::string term = cast(operand(v));
      if (shift)
        term = "(" + term + " << " + std::to_string(shift) + ")";
      text += (i ? " | " : "") + term;
    }
    return text + ")";
  }
  if (auto parity = dyn_cast<comb::ParityOp>(op)) {
    // The parity of the exclusive or of the chunks of 64 bits of the input.
    unsigned w = width(parity.getInput());
    std::string in = x(0);
    std::string chunks;
    for (unsigned low = 0; low < std::max(w, 1u); low += 64)
      chunks += (low ? " ^ " : "") + std::string("(unsigned long long)(") +
                (low ? "(" + in + " >> " + std::to_string(low) + ")" : in) +
                ")";
    return cast("__builtin_parityll(" + chunks + ")");
  }
  if (auto replicate = dyn_cast<comb::ReplicateOp>(op)) {
    unsigned w = width(replicate.getInput());
    unsigned total = width(replicate);
    if (w == total)
      return x(0);
    if (w == 1)
      return "(" + defaultValue(resultType) + " - " + cast(x(0)) + ")";
    // The input times a constant with a one at each copy places the copies,
    // since they do not overlap.
    APInt ones(total, 0);
    for (unsigned i = 0; i < total; i += w)
      ones.setBit(i);
    return "(" + cast(x(0)) + " * " + literal(ones) + ")";
  }
  if (isa<comb::MuxOp, arith::SelectOp>(op))
    return "(" + x(0) + " ? " + x(1) + " : " + x(2) + ")";
  if (isa<arith::ExtUIOp, arith::TruncIOp>(op))
    return cast(x(0));
  if (isa<arith::ExtSIOp>(op))
    return cast(signedView(x(0), width(op.getOperand(0))));
  if (auto create = dyn_cast<hw::StructCreateOp>(op)) {
    if (create.getInput().empty())
      return defaultValue(resultType);
    std::string text = "((" + typeName(resultType) + "){";
    for (auto [i, v] : llvm::enumerate(create.getInput()))
      text += (i ? ", " : " ") + operand(v);
    return text + " })";
  }
  if (auto extract = dyn_cast<hw::StructExtractOp>(op))
    return x(0) + "." + identifier(extract.getFieldName());
  if (auto constant = dyn_cast<hw::AggregateConstantOp>(op))
    return aggregateLiteral(constant.getFieldsAttr(), constant.getType());
  if (auto create = dyn_cast<hw::ArrayCreateOp>(op)) {
    // The first operand has the highest index.
    std::string text = "((" + typeName(resultType) + "){{";
    for (auto [i, v] : llvm::enumerate(llvm::reverse(create.getInputs())))
      text += (i ? ", " : " ") + operand(v);
    return text + " }})";
  }
  if (isa<hw::ArrayGetOp>(op))
    return x(0) + ".e[" + x(1) + "]";
  if (isa<ISA::EnumEqOp>(op))
    return compare("==", false);
  if (isa<ub::PoisonOp, ISA::ArbitraryOp>(op))
    return defaultValue(resultType);
  return std::nullopt;
}

//===----------------------------------------------------------------------===//
// Roots
//===----------------------------------------------------------------------===//

/// Returns whether the root can read and update the array of a state input
/// in its field, with the versions of the array that stand for the field.
/// The versions are the input, the results of array_inject on a version, and
/// the block arguments that versions flow into. An update in place is
/// faithful when one version is current at each point, as the field is:
/// every read and update applies to the current version, every block
/// argument that is a version receives the current version from each
/// predecessor, a block without one inherits the same current version from
/// each predecessor, each return writes the current version back to the
/// field, and no cut runs after an update, since a cut may read the state.
/// An array that the root does not write back is read in its field.
bool Emitter::updatesInPlace(func::FuncOp func, BlockArgument input,
                             SmallPtrSetImpl<Value> &versions) {
  StringRef name =
      func.getArgAttrOfType<StringAttr>(input.getArgNumber(), "isa.input")
          .getValue();
  if (!name.starts_with("global:"))
    return false;
  const Place &place = iface->placeOf(name);
  if (place.index || iface->typeAt(place) != input.getType())
    return false;
  // The root writes the array back as a whole and writes none of its
  // elements on their own.
  std::optional<unsigned> output;
  for (unsigned i = 0; i < func.getNumResults(); ++i) {
    StringRef out =
        func.getResultAttrOfType<StringAttr>(i, "isa.output").getValue();
    if (!out.starts_with("global:"))
      continue;
    const Place &p = iface->placeOf(out);
    if (p.field != place.field)
      continue;
    if (p.index || output)
      return false;
    output = i;
  }

  SmallVector<Value> worklist{input};
  versions.insert(input);
  while (!worklist.empty()) {
    Value v = worklist.pop_back_val();
    for (OpOperand &use : v.getUses()) {
      Operation *user = use.getOwner();
      if (isa<hw::ArrayGetOp>(user) && use.getOperandNumber() == 0)
        continue;
      if (auto inject = dyn_cast<hw::ArrayInjectOp>(user)) {
        if (use.getOperandNumber() != 0 || !output)
          return false;
        if (versions.insert(inject.getResult()).second)
          worklist.push_back(inject.getResult());
        continue;
      }
      if (isa<func::ReturnOp>(user)) {
        if (!output || use.getOperandNumber() != *output)
          return false;
        continue;
      }
      auto branch = dyn_cast<BranchOpInterface>(user);
      if (!branch)
        return false;
      bool found = false;
      for (unsigned i = 0; i < user->getNumSuccessors(); ++i) {
        SuccessorOperands operands = branch.getSuccessorOperands(i);
        for (unsigned k = 0; k < operands.size(); ++k) {
          if (operands.getOperandIndex(k) != use.getOperandNumber())
            continue;
          found = true;
          BlockArgument arg = user->getSuccessor(i)->getArgument(k);
          if (versions.insert(arg).second)
            worklist.push_back(arg);
        }
      }
      if (!found)
        return false;
    }
  }

  // The current version along the blocks in reverse post-order.
  DenseMap<Block *, Value> entryVersion, exitVersion;
  Block *entry = &func.getBody().front();
  for (Block *block : llvm::ReversePostOrderTraversal<Block *>(entry)) {
    Value current;
    for (BlockArgument arg : block->getArguments())
      if (versions.contains(arg)) {
        if (current)
          return false;
        current = arg;
      }
    if (block == entry) {
      current = input;
    } else if (!current) {
      for (Block *pred : block->getPredecessors()) {
        auto it = exitVersion.find(pred);
        if (it == exitVersion.end())
          continue;
        if (current && current != it->second)
          return false;
        current = it->second;
      }
      if (!current)
        return false;
    }
    entryVersion[block] = current;
    for (Operation &op : *block) {
      if (isa<ISA::CutOp>(op) && current != input)
        return false;
      for (Value v : op.getOperands())
        if (versions.contains(v) && v != current)
          return false;
      if (auto inject = dyn_cast<hw::ArrayInjectOp>(op))
        if (versions.contains(inject.getInput()))
          current = inject.getResult();
    }
    exitVersion[block] = current;
  }
  // Predecessors along back edges were not known when their successors were
  // visited.
  for (auto &[block, version] : entryVersion) {
    if (llvm::any_of(block->getArguments(),
                     [&](BlockArgument a) { return versions.contains(a); }))
      continue;
    for (Block *pred : block->getPredecessors()) {
      auto it = exitVersion.find(pred);
      if (it != exitVersion.end() && it->second != version)
        return false;
    }
  }
  return true;
}

void Emitter::findInPlace(func::FuncOp func) {
  inPlace.clear();
  for (BlockArgument input : func.getBody().front().getArguments()) {
    if (!llvm::isa<hw::ArrayType>(input.getType()))
      continue;
    SmallPtrSet<Value, 8> versions;
    if (!updatesInPlace(func, input, versions))
      continue;
    StringRef name =
        func.getArgAttrOfType<StringAttr>(input.getArgNumber(), "isa.input")
            .getValue();
    std::string field = "s->" + iface->placeOf(name).field;
    for (Value v : versions)
      inPlace[v] = field;
  }
}

void Emitter::emitJump(Block *dest, OperandRange args, StringRef indent) {
  std::string label = "L" + std::to_string(blockIds[dest]);
  // A value passed to the block may be an argument of the block itself, in
  // which case the arguments are assigned through temporaries.
  bool parallel = llvm::any_of(args, [&](Value v) {
    auto arg = llvm::dyn_cast<BlockArgument>(v);
    return arg && arg.getOwner() == dest;
  });
  // An array updated in place is already in its field.
  auto assigned = [&](unsigned i) {
    return !inPlace.count(dest->getArgument(i));
  };
  line(indent + "{");
  if (parallel) {
    for (auto [i, v] : llvm::enumerate(args))
      if (assigned(i))
        line(indent + "  " + typeName(v.getType()) + " t" + std::to_string(i) +
             " = " + operand(v) + ";");
    for (auto [i, v] : llvm::enumerate(args))
      if (assigned(i))
        line(indent + "  " + operand(dest->getArgument(i)) + " = t" +
             std::to_string(i) + ";");
  } else {
    for (auto [i, v] : llvm::enumerate(args))
      if (assigned(i))
        line(indent + "  " + operand(dest->getArgument(i)) + " = " +
             operand(v) + ";");
  }
  line(indent + "  goto " + label + ";");
  line(indent + "}");
}

bool Emitter::emitReturn(func::ReturnOp op) {
  std::string outcome;
  for (auto [i, v] : llvm::enumerate(op.getOperands())) {
    StringRef name =
        current.getResultAttrOfType<StringAttr>(i, "isa.output").getValue();
    if (name == "outcome") {
      outcome = operand(v);
      continue;
    }
    if (name.consume_front("payload:")) {
      line("  s->payload." + identifier(name) + " = " + operand(v) + ";");
      continue;
    }
    if (name == "result" || name.starts_with("result:")) {
      line("  r->" + leafField(current, name) + " = " + operand(v) + ";");
      continue;
    }
    if (inPlace.count(v))
      continue;
    const Place &place = iface->placeOf(name);
    std::string value = operand(v);
    // A bounded integer narrower than its field is sign extended.
    Type field = iface->typeAt(place);
    if (field != v.getType())
      value = "((" + typeName(field) + ")" + signedView(value, width(v)) + ")";
    std::string target = "s->" + place.field;
    if (place.index)
      target += ".e[" + std::to_string(*place.index) + "]";
    line("  " + target + " = " + value + ";");
  }
  line("  return " + outcome + ";");
  return !hadError;
}

std::string Emitter::inputExpression(func::FuncOp func, unsigned i) {
  Type type = func.getArgumentTypes()[i];
  StringRef name = func.getArgAttrOfType<StringAttr>(i, "isa.input").getValue();
  if (name.consume_front("encoding[")) {
    unsigned low = 0;
    name.drop_back().split(':').second.getAsInteger(10, low);
    return "((" + typeName(type) + ")(instr >> " + std::to_string(low) + "))";
  }
  if (name.consume_front("impdef:"))
    return "s->impdef." + identifier(name);
  if (name.starts_with("argument:"))
    return "a->" + leafField(func, name);
  const Place &place = iface->placeOf(name);
  std::string field = "s->" + place.field;
  if (place.index)
    return field + ".e[" + std::to_string(*place.index) + "]";
  // A bounded integer of a wider field is truncated, which keeps its value.
  if (iface->typeAt(place) != type)
    return "((" + typeName(type) + ")" + field + ")";
  return field;
}

bool Emitter::emitOp(Operation &op) {
  if (auto c = dyn_cast<hw::ConstantOp>(op)) {
    names[c] = literal(c.getValue());
    return true;
  }
  if (auto c = dyn_cast<arith::ConstantOp>(op)) {
    auto attr = llvm::dyn_cast<IntegerAttr>(c.getValue());
    if (!attr || !llvm::isa<IntegerType>(c.getType()))
      return fail(op.getLoc(), "unsupported constant");
    names[c] = literal(attr.getValue());
    return true;
  }
  if (auto c = dyn_cast<ISA::EnumConstantOp>(op)) {
    auto type = llvm::cast<ISA::EnumType>(c.getType());
    if (type.getName().getValue() == "Outcome") {
      auto it = outcomeIndex.find(c.getLabel());
      if (it == outcomeIndex.end())
        return fail(op.getLoc(), "unknown outcome " + c.getLabel());
      names[c] = "ISAKIT_OUTCOME_" + identifier(c.getLabel());
      return true;
    }
    names[c] = labelValue(type, c.getLabel());
    return true;
  }
  if (auto br = dyn_cast<cf::BranchOp>(op)) {
    emitJump(br.getDest(), br.getDestOperands(), "  ");
    return true;
  }
  if (auto br = dyn_cast<cf::CondBranchOp>(op)) {
    line("  if (" + operand(br.getCondition()) + ")");
    emitJump(br.getTrueDest(), br.getTrueDestOperands(), "  ");
    line("  else");
    emitJump(br.getFalseDest(), br.getFalseDestOperands(), "  ");
    return true;
  }
  if (auto ret = dyn_cast<func::ReturnOp>(op))
    return emitReturn(ret);
  if (isa<ISA::UnreachableOp>(op)) {
    // A runtime may define the macro to return, in which case the root
    // reports that it decoded nothing.
    line("  ISAKIT_UNREACHABLE();");
    line("  return ISAKIT_OUTCOME_Undecoded;");
    return true;
  }
  if (auto inject = dyn_cast<hw::StructInjectOp>(op)) {
    std::string name = define(inject.getResult());
    line("  " + name + " = " + operand(inject.getInput()) + ";");
    line("  " + name + "." + identifier(inject.getFieldName()) + " = " +
         operand(inject.getNewValue()) + ";");
    return true;
  }
  if (auto inject = dyn_cast<hw::ArrayInjectOp>(op)) {
    auto it = inPlace.find(inject.getResult());
    if (it != inPlace.end()) {
      names[inject.getResult()] = it->second;
      line("  " + it->second + ".e[" + operand(inject.getIndex()) +
           "] = " + operand(inject.getElement()) + ";");
      return true;
    }
    std::string name = define(inject.getResult());
    line("  " + name + " = " + operand(inject.getInput()) + ";");
    line("  " + name + ".e[" + operand(inject.getIndex()) +
         "] = " + operand(inject.getElement()) + ";");
    return true;
  }
  if (auto cut = dyn_cast<ISA::CutOp>(op)) {
    const Cut &c = cuts[cutsByName[cutName(cut)]];
    std::string call = "isakit_cut_" + identifier(c.name) + "(s";
    for (auto [i, v] : llvm::enumerate(cut.getArgs()))
      call += ", " + convert(operand(v), v.getType(), c.operands[i]);
    call += ")";
    if (cut.getNumResults() == 0) {
      line("  " + call + ";");
      return !hadError;
    }
    if (cut.getNumResults() == 1 &&
        cut.getResult(0).getType() == c.results[0]) {
      line("  " + define(cut.getResult(0)) + " = " + call + ";");
      return !hadError;
    }
    std::string returned = "c" + std::to_string(counter++);
    decls += "  " + cutResultType(c) + " " + returned + ";\n";
    line("  " + returned + " = " + call + ";");
    for (auto [i, result] : llvm::enumerate(cut.getResults())) {
      std::string field = cut.getNumResults() == 1
                              ? returned
                              : returned + ".r" + std::to_string(i);
      line("  " + define(result) + " = " +
           convert(field, c.results[i], result.getType()) + ";");
    }
    return !hadError;
  }
  if (op.getNumResults() == 1)
    if (std::optional<std::string> e = expression(op)) {
      std::string text = *e;
      line("  " + define(op.getResult(0)) + " = " + text + ";");
      return !hadError;
    }
  return fail(op.getLoc(), "unsupported operation " +
                               op.getName().getStringRef() + " in " +
                               current.getSymName());
}

bool Emitter::emitFunction(func::FuncOp func, std::string &out) {
  names.clear();
  blockIds.clear();
  counter = 0;
  decls.clear();
  body.clear();
  current = func;
  Region &region = func.getBody();
  for (auto [i, block] : llvm::enumerate(region))
    blockIds[&block] = i;
  Block &entry = region.front();
  findInPlace(func);
  for (auto [i, arg] : llvm::enumerate(entry.getArguments())) {
    if (arg.use_empty())
      continue;
    auto it = inPlace.find(arg);
    if (it != inPlace.end()) {
      names[arg] = it->second;
      continue;
    }
    std::string name = "a" + std::to_string(i);
    names[arg] = name;
    decls += "  " + typeName(arg.getType()) + " " + name + " = " +
             inputExpression(func, i) + ";\n";
  }
  for (Block &block : region) {
    if (&block == &entry)
      continue;
    for (auto [i, arg] : llvm::enumerate(block.getArguments())) {
      auto it = inPlace.find(arg);
      if (it != inPlace.end()) {
        names[arg] = it->second;
        continue;
      }
      std::string name =
          "b" + std::to_string(blockIds[&block]) + "_" + std::to_string(i);
      names[arg] = name;
      decls += "  " + typeName(arg.getType()) + " " + name + ";\n";
    }
  }
  // In reverse post-order every block follows the blocks that dominate it,
  // so the definition of a value precedes its uses. Unreachable blocks are
  // left out.
  for (Block *block : llvm::ReversePostOrderTraversal<Block *>(&entry)) {
    if (block != &entry)
      body += "L" + std::to_string(blockIds[block]) + ":;\n";
    for (Operation &op : *block)
      if (!emitOp(op))
        return false;
  }
  if (func->hasAttr("isa.fixed"))
    out += "// This root takes zero for an ARBITRARY integer without a "
           "range, so it\n// holds for that choice only.\n";
  out += rootSignature(func) + " {\n";
  out += decls;
  out += body;
  out += "}\n\n";
  return !hadError;
}

//===----------------------------------------------------------------------===//
// The model
//===----------------------------------------------------------------------===//

/// Returns the smallest unsigned type that holds the positions of labels.
static std::string labelStorage(size_t count) {
  return count <= 256 ? "uint8_t" : count <= 65536 ? "uint16_t" : "uint32_t";
}

void Emitter::emitState(llvm::raw_ostream &os) {
  auto structName = [](StringRef access) {
    std::string name = "isakit_state";
    if (!access.empty())
      name += "_" + identifier(access);
    return name;
  };
  // The members of each structure in order of first use, by access path.
  llvm::StringMap<SmallVector<std::pair<std::string, std::string>>> members;
  llvm::StringSet<> seen;
  auto addMember = [&](StringRef path, const std::string &type) {
    size_t dot = path.rfind('.');
    StringRef parent = dot == StringRef::npos ? "" : path.substr(0, dot);
    StringRef name = dot == StringRef::npos ? path : path.substr(dot + 1);
    members[parent].push_back({type, name.str()});
  };
  for (const StateField &field : iface->fields) {
    StringRef path = field.name;
    for (size_t dot = path.find('.'); dot != StringRef::npos;
         dot = path.find('.', dot + 1)) {
      StringRef interior = path.substr(0, dot);
      if (seen.insert(interior).second)
        addMember(interior, "struct " + structName(interior));
    }
    addMember(path, typeName(field.type));
  }
  SmallVector<std::string> order(iface->interiors.begin(),
                                 iface->interiors.end());
  llvm::stable_sort(order, [](const std::string &a, const std::string &b) {
    return llvm::count(a, '.') > llvm::count(b, '.');
  });
  for (const std::string &interior : order) {
    os << "struct " << structName(interior) << " {\n";
    for (auto &[type, name] : members[interior])
      os << "  " << type << " " << name << ";\n";
    os << "};\n\n";
  }
  if (!impdefs.empty()) {
    os << "struct isakit_impdefs {\n";
    for (auto &[name, type] : impdefs)
      os << "  " << typeName(type) << " " << identifier(name) << ";\n";
    os << "};\n\n";
  }
  if (!iface->payloads.empty()) {
    os << "struct isakit_payloads {\n";
    for (auto &[name, type] : iface->payloads)
      os << "  " << typeName(type) << " " << identifier(name) << ";\n";
    os << "};\n\n";
  }
  os << "struct isakit_state {\n";
  for (auto &[type, name] : members[""])
    os << "  " << type << " " << name << ";\n";
  if (!impdefs.empty())
    os << "  struct isakit_impdefs impdef;\n";
  if (!iface->payloads.empty())
    os << "  struct isakit_payloads payload;\n";
  if (members[""].empty() && impdefs.empty() && iface->payloads.empty())
    os << "  uint8_t empty;\n";
  os << "};\n\n";
  // The runtime tests which parts of the state the model has.
  for (const StateField &field : iface->fields)
    os << "#define ISAKIT_STATE_" << identifier(field.name) << " 1\n";
  for (auto &[name, type] : impdefs)
    os << "#define ISAKIT_IMPDEF_" << identifier(name) << " 1\n";
  os << "\n";
}

void Emitter::emitHeader(llvm::raw_ostream &os) {
  os << "// Generated by isakit.\n\n";
  os << "#ifndef ISAKIT_MODEL_H\n#define ISAKIT_MODEL_H\n\n";
  os << "#include <stdint.h>\n\n";
  os << "#ifndef ISAKIT_UNREACHABLE\n"
        "#define ISAKIT_UNREACHABLE() __builtin_trap()\n#endif\n\n";
  // A bit-precise integer has at least one bit, so a value of no bits, such
  // as the index of an array of one element, is held in one bit that is
  // always zero.
  for (unsigned w : widths)
    os << "typedef unsigned _BitInt(" << std::max(w, 1u) << ") isakit_b" << w
       << ";\n";
  os << "\n";
  for (const auto &key : clmuls) {
    auto [m, n, w] = key;
    std::string r = "isakit_b" + std::to_string(w);
    os << "static inline " << r << " " << clmulName(key) << "(isakit_b" << m
       << " a, isakit_b" << n << " b) {\n"
       << "  " << r << " r = 0;\n"
       << "  for (unsigned i = 0; i < " << m << "; ++i)\n"
       << "    if ((a >> i) & 1)\n"
       << "      r ^= (" << r << ")b << i;\n"
       << "  return r;\n}\n\n";
  }

  os << "typedef " << labelStorage(iface->outcomes.size())
     << " isakit_outcome;\n";
  // The outcomes are macros so that a runtime can test which ones a model
  // has.
  for (auto [i, label] : llvm::enumerate(iface->outcomes))
    os << "#define ISAKIT_OUTCOME_" << identifier(label) << " " << i << "\n";
  os << "#define ISAKIT_OUTCOME_COUNT " << iface->outcomes.size() << "\n";
  os << "extern const char *const isakit_outcome_names[];\n\n";

  for (ISA::EnumType enumType : enums) {
    os << "typedef " << labelStorage(enumType.getLabels().size()) << " "
       << typeName(enumType) << ";\n";
    os << "enum {\n";
    for (unsigned i = 0; i < enumType.getLabels().size(); ++i)
      os << "  " << labelName(enumType, i) << " = " << i << ",\n";
    os << "};\n\n";
  }

  for (Type type : aggregates) {
    std::string name = aggregateNames[type];
    os << "typedef struct " << name << " {\n";
    if (auto array = llvm::dyn_cast<hw::ArrayType>(type)) {
      os << "  " << typeName(array.getElementType()) << " e["
         << paddedLength(array.getNumElements()) << "];\n";
    } else {
      auto structType = llvm::cast<hw::StructType>(type);
      for (auto field : structType.getElements())
        os << "  " << typeName(field.type) << " "
           << identifier(field.name.getValue()) << ";\n";
      if (structType.getElements().empty())
        os << "  uint8_t empty;\n";
    }
    os << "} " << name << ";\n\n";
  }

  emitState(os);

  if (!cuts.empty()) {
    os << "// The cuts, which the runtime defines with these macros as the "
          "heads of\n// their definitions.\n";
    for (const Cut &cut : cuts) {
      if (cut.results.size() > 1) {
        os << cutResultType(cut) << " {\n";
        for (auto [i, type] : llvm::enumerate(cut.results))
          os << "  " << typeName(type) << " r" << i << ";\n";
        os << "};\n";
      }
      std::string macro = "ISAKIT_CUT_" + identifier(cut.name);
      os << "#define " << macro << " " << cutSignature(cut) << "\n";
      os << macro << ";\n";
    }
    os << "\n";
  }

  std::string window = windowType();
  for (func::FuncOp func : iface->roots) {
    // A root that takes arguments has structures of its arguments and its
    // results, each with a field for every leaf.
    if (takesArguments(func)) {
      std::string name = rootName(func);
      os << "struct " << name << "_args {\n";
      bool any = false;
      for (unsigned i = 0; i < func.getNumArguments(); ++i) {
        StringRef input =
            func.getArgAttrOfType<StringAttr>(i, "isa.input").getValue();
        if (!input.starts_with("argument:"))
          continue;
        os << "  " << typeName(func.getArgumentTypes()[i]) << " "
           << leafField(func, input) << ";\n";
        any = true;
      }
      if (!any)
        os << "  char unused;\n";
      os << "};\n\nstruct " << name << "_result {\n";
      any = false;
      for (unsigned i = 0; i < func.getNumResults(); ++i) {
        StringRef output =
            func.getResultAttrOfType<StringAttr>(i, "isa.output").getValue();
        if (output != "result" && !output.starts_with("result:"))
          continue;
        os << "  " << typeName(func.getResultTypes()[i]) << " "
           << leafField(func, output) << ";\n";
        any = true;
      }
      if (!any)
        os << "  char unused;\n";
      os << "};\n\n";
    }
    os << rootSignature(func) << ";\n";
  }
  os << "\ntypedef isakit_outcome (*isakit_root_fn)(struct isakit_state *s, "
     << window << " instr);\n\n";
  os << "// Returns the root of the encoding of an instruction, or a null "
        "pointer\n// when no root decodes it.\n";
  os << "isakit_root_fn isakit_decode(" << window << " instr);\n\n";
  os << "// Decodes an instruction and runs the root of its encoding.\n";
  os << "isakit_outcome isakit_step(struct isakit_state *s, " << window
     << " instr);\n\n";
  os << "#endif // ISAKIT_MODEL_H\n";
}

/// Returns the condition under which a word matches an encoding.
static std::string matchCondition(const Encoding &e) {
  auto hex = [](const APInt &v) {
    return "0x" + llvm::toString(v, 16, /*Signed=*/false) + "u";
  };
  std::string text = "(instr & " + hex(e.mask) + ") == " + hex(e.value);
  for (auto &[mask, value] : e.exclude)
    text += " && (instr & " + hex(mask) + ") != " + hex(value);
  return text;
}

/// Emits a decision tree over the roots of a set that returns the root of an
/// instruction. Each node tests the bit that splits the set most evenly, and
/// a root that leaves the bit free goes to both sides. A small set, or one
/// that no bit splits, tests the roots in turn, which is correct because
/// their conditions are disjoint.
void Emitter::emitDecode(ArrayRef<std::pair<func::FuncOp, Encoding>> roots,
                         ArrayRef<unsigned> set, const llvm::BitVector &known,
                         unsigned indent, llvm::raw_ostream &os) {
  std::string pad(indent, ' ');
  std::optional<unsigned> best;
  size_t bestCost = set.size();
  if (set.size() > 4) {
    for (unsigned bit = 0; bit < iface->window; ++bit) {
      if (known[bit])
        continue;
      size_t zeros = 0, ones = 0, free = 0;
      for (unsigned i : set) {
        const Encoding &e = roots[i].second;
        if (!e.mask[bit])
          ++free;
        else if (e.value[bit])
          ++ones;
        else
          ++zeros;
      }
      if (!zeros || !ones)
        continue;
      size_t cost = std::max(zeros, ones) + free;
      if (cost < bestCost) {
        bestCost = cost;
        best = bit;
      }
    }
  }
  if (!best) {
    for (unsigned i : set)
      os << pad << "if (" << matchCondition(roots[i].second) << ")\n"
         << pad << "  return " << rootName(roots[i].first) << ";\n";
    os << pad << "return 0;\n";
    return;
  }
  SmallVector<unsigned> zeros, ones;
  for (unsigned i : set) {
    const Encoding &e = roots[i].second;
    if (!e.mask[*best] || !e.value[*best])
      zeros.push_back(i);
    if (!e.mask[*best] || e.value[*best])
      ones.push_back(i);
  }
  os << pad << "if (instr & (1u << " << *best << ")) {\n";
  llvm::BitVector next = known;
  next.set(*best);
  emitDecode(roots, ones, next, indent + 2, os);
  os << pad << "} else {\n";
  emitDecode(roots, zeros, next, indent + 2, os);
  os << pad << "}\n";
}

/// Emits the decoder of a window wider than a word as a table of the fixed
/// bits and the exclusions of the roots, in buckets by the value of the first
/// byte of the window, which the decoder searches in the order of the module.
/// A root whose first byte leaves bits free is in the bucket of each value it
/// admits. The table compiles in time linear in the roots, where a decision
/// tree over the bits of a wide window repeats the roots that leave a bit
/// free on both of its sides.
void Emitter::emitDecodeTable(ArrayRef<std::pair<func::FuncOp, Encoding>> roots,
                              llvm::raw_ostream &os) {
  std::string window = windowType();
  std::vector<std::vector<unsigned>> buckets(256);
  for (auto [i, root] : llvm::enumerate(roots)) {
    uint64_t mask = root.second.mask.extractBitsAsZExtValue(8, 0);
    uint64_t value = root.second.value.extractBitsAsZExtValue(8, 0);
    for (uint64_t byte = 0; byte < 256; ++byte)
      if ((byte & mask) == value)
        buckets[byte].push_back(i);
  }
  std::vector<unsigned> firstExclusion;
  os << "static const struct {\n  " << window << " mask, value;\n"
     << "} isakit_decode_exclusions[] = {\n";
  unsigned exclusions = 0;
  for (auto &[func, encoding] : roots) {
    firstExclusion.push_back(exclusions);
    for (auto &[mask, value] : encoding.exclude) {
      os << "  {" << literal(mask) << ", " << literal(value) << "},\n";
      ++exclusions;
    }
  }
  firstExclusion.push_back(exclusions);
  // An array has at least one element.
  if (exclusions == 0)
    os << "  {0, 0},\n";
  os << "};\n\n";
  os << "static const struct {\n  " << window << " mask, value;\n"
     << "  unsigned exclusions, end;\n  isakit_root_fn root;\n"
     << "} isakit_decode_entries[] = {\n";
  std::vector<unsigned> starts;
  unsigned entries = 0;
  for (const std::vector<unsigned> &bucket : buckets) {
    starts.push_back(entries);
    for (unsigned i : bucket) {
      const Encoding &e = roots[i].second;
      os << "  {" << literal(e.mask) << ", " << literal(e.value) << ", "
         << firstExclusion[i] << ", " << firstExclusion[i + 1] << ", "
         << rootName(roots[i].first) << "},\n";
      ++entries;
    }
  }
  starts.push_back(entries);
  if (entries == 0)
    os << "  {0, 0, 0, 0, 0},\n";
  os << "};\n\n";
  os << "static const unsigned isakit_decode_buckets[257] = {";
  for (auto [i, start] : llvm::enumerate(starts))
    os << (i % 8 ? " " : "\n  ") << start << ",";
  os << "\n};\n\n";
  os << "isakit_root_fn isakit_decode(" << window << " instr) {\n"
     << "  unsigned byte = (unsigned)(instr & 255);\n"
     << "  for (unsigned i = isakit_decode_buckets[byte];\n"
     << "       i < isakit_decode_buckets[byte + 1]; ++i) {\n"
     << "    if ((instr & isakit_decode_entries[i].mask) !=\n"
     << "        isakit_decode_entries[i].value)\n"
     << "      continue;\n"
     << "    unsigned j = isakit_decode_entries[i].exclusions;\n"
     << "    while (j < isakit_decode_entries[i].end &&\n"
     << "           (instr & isakit_decode_exclusions[j].mask) !=\n"
     << "               isakit_decode_exclusions[j].value)\n"
     << "      ++j;\n"
     << "    if (j == isakit_decode_entries[i].end)\n"
     << "      return isakit_decode_entries[i].root;\n"
     << "  }\n"
     << "  return 0;\n"
     << "}\n\n";
}

void Emitter::emitStep(llvm::raw_ostream &os) {
  SmallVector<std::pair<func::FuncOp, Encoding>> roots;
  for (func::FuncOp func : iface->roots)
    if (std::optional<Encoding> encoding = encodingOf(func))
      roots.push_back({func, *encoding});
  std::string window = windowType();
  if (iface->window == 32) {
    SmallVector<unsigned> set;
    for (unsigned i = 0; i < roots.size(); ++i)
      set.push_back(i);
    os << "isakit_root_fn isakit_decode(" << window << " instr) {\n";
    emitDecode(roots, set, llvm::BitVector(iface->window), 2, os);
    os << "}\n\n";
  } else {
    emitDecodeTable(roots, os);
  }
  os << "isakit_outcome isakit_step(struct isakit_state *s, " << window
     << " instr) "
        "{\n"
        "  isakit_root_fn root = isakit_decode(instr);\n"
        "  return root ? root(s, instr) : ISAKIT_OUTCOME_Undecoded;\n}\n";
}

LogicalResult Emitter::run(Files &files) {
  if (ISA::getStage(module) == ISA::Stage::Dynamic)
    return module.emitError("the C backend requires static IR, but the "
                            "module is dynamic IR");
  if (options.inlineHeader && (options.parts > 1 || options.checks))
    return module.emitError("a C model with an inline header has one part "
                            "and no checks");
  if (failed(collect()))
    return failure();

  // Each root goes to the part with the least text so far.
  unsigned parts = std::max(options.parts, 1u);
  std::vector<std::string> roots(parts);
  for (func::FuncOp func : iface->roots) {
    std::string text;
    if (!emitFunction(func, text))
      return failure();
    auto smallest = llvm::min_element(
        roots, [](auto &a, auto &b) { return a.size() < b.size(); });
    *smallest += text;
  }

  {
    llvm::raw_string_ostream os(files.header);
    emitHeader(os);
  }
  if (hadError)
    return failure();

  std::string preamble = options.inlineHeader
                             ? files.header + "\n"
                             : "// Generated by isakit.\n\n#include " +
                                   stringLiteral(options.header) + "\n\n";
  files.sources.assign(parts == 1 ? 1 : parts + 1, preamble);
  {
    llvm::raw_string_ostream os(files.sources[0]);
    os << "const char *const isakit_outcome_names[] = {\n";
    for (const std::string &label : iface->outcomes)
      os << "  " << stringLiteral(label) << ",\n";
    os << "};\n\n";
    if (parts == 1)
      os << roots[0];
    emitStep(os);
  }
  if (parts > 1)
    for (unsigned i = 0; i < parts; ++i)
      files.sources[i + 1] += roots[i];

  if (options.checks) {
    llvm::raw_string_ostream checks(files.checks);
    if (!emitChecks(checks))
      return failure();
  }
  return failure(hadError);
}

//===----------------------------------------------------------------------===//
// Checks
//===----------------------------------------------------------------------===//

/// Returns a value of a type as a value of a type that mergeTypes relates to
/// it, with bounded integers sign extended.
static RuntimeValue widenValue(const RuntimeValue &v, Type from, Type to) {
  if (from == to || v.isUnspecified())
    return v;
  if (llvm::isa<IntegerType>(from))
    return v.getKind() == RuntimeValue::Kind::Bits
               ? RuntimeValue::bits(
                     v.getBits().sext(to.getIntOrFloatBitWidth()))
               : v;
  auto sf = llvm::cast<hw::StructType>(from);
  auto st = llvm::cast<hw::StructType>(to);
  Elements elements;
  for (auto [i, e] : llvm::enumerate(v.getElements()))
    elements.push_back(
        widenValue(e, sf.getElements()[i].type, st.getElements()[i].type));
  return RuntimeValue::aggregate(std::move(elements));
}

/// Encodes a value as 64-bit words: an integer as its words from the least
/// significant, a label as its position, a structure as its fields in order,
/// and an array as its elements. An unspecified value encodes as zeros.
void Emitter::encodeWords(const RuntimeValue &v, Type type,
                          SmallVectorImpl<uint64_t> &words) {
  if (auto integer = llvm::dyn_cast<IntegerType>(type)) {
    unsigned w = integer.getWidth();
    APInt bits(w, 0);
    if (v.getKind() == RuntimeValue::Kind::Bool)
      bits = APInt(1, v.getBool());
    else if (v.getKind() == RuntimeValue::Kind::Bits)
      bits = v.getBits();
    for (unsigned i = 0; i < wordsOf(w); ++i)
      words.push_back(
          bits.extractBitsAsZExtValue(std::min(64u, w - 64 * i), 64 * i));
    return;
  }
  if (llvm::isa<ISA::EnumType>(type)) {
    words.push_back(v.getKind() == RuntimeValue::Kind::Label ? v.getLabel()
                                                             : 0);
    return;
  }
  bool known = v.getKind() == RuntimeValue::Kind::Aggregate;
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    for (auto [i, field] : llvm::enumerate(structType.getElements()))
      encodeWords(known ? v.getElements()[i] : RuntimeValue(), field.type,
                  words);
    return;
  }
  auto array = llvm::cast<hw::ArrayType>(type);
  for (size_t i = 0; i < array.getNumElements(); ++i)
    encodeWords(known ? v.getElements()[i] : RuntimeValue(),
                array.getElementType(), words);
}

std::string Emitter::valueLiteral(const RuntimeValue &v, Type type) {
  if (auto integer = llvm::dyn_cast<IntegerType>(type)) {
    if (v.getKind() == RuntimeValue::Kind::Bool)
      return literal(APInt(1, v.getBool()));
    if (v.getKind() == RuntimeValue::Kind::Bits)
      return literal(v.getBits());
    return literal(APInt(integer.getWidth(), 0));
  }
  if (llvm::isa<ISA::EnumType>(type))
    return "((" + typeName(type) + ")" +
           std::to_string(
               v.getKind() == RuntimeValue::Kind::Label ? v.getLabel() : 0) +
           ")";
  if (v.getKind() != RuntimeValue::Kind::Aggregate)
    return defaultValue(type);
  std::string text = "((" + typeName(type) + "){";
  if (auto structType = llvm::dyn_cast<hw::StructType>(type)) {
    if (structType.getElements().empty())
      return defaultValue(type);
    for (auto [i, field] : llvm::enumerate(structType.getElements()))
      text += (i ? ", " : " ") + valueLiteral(v.getElements()[i], field.type);
    return text + " })";
  }
  auto array = llvm::cast<hw::ArrayType>(type);
  text += "{";
  for (auto [i, e] : llvm::enumerate(v.getElements()))
    text += (i ? ", " : " ") + valueLiteral(e, array.getElementType());
  return text + " }})";
}

/// Returns the suffix of the names of the encoder and decoder of a type.
std::string Emitter::coderName(Type type) {
  return StringRef(typeName(type)).drop_front(strlen("isakit_")).str();
}

void Emitter::emitCoders(llvm::raw_ostream &os) {
  const char *attrs = "static __attribute__((unused)) ";
  for (unsigned w : widths) {
    std::string t = "isakit_b" + std::to_string(w);
    std::string n = "b" + std::to_string(w);
    os << attrs << "void enc_" << n << "(uint64_t **p, " << t << " v) {\n";
    for (unsigned i = 0; i < wordsOf(w); ++i) {
      std::string part = i ? "(v >> " + std::to_string(64 * i) + ")" : "v";
      os << "  *(*p)++ = (uint64_t)" << part << ";\n";
    }
    os << "}\n";
    os << attrs << t << " dec_" << n << "(const uint64_t **p) {\n";
    os << "  " << t << " v = 0;\n";
    for (unsigned i = 0; i < wordsOf(w); ++i) {
      std::string shift = i ? " << " + std::to_string(64 * i) : "";
      os << "  v |= (" << t << ")next(p)" << shift << ";\n";
    }
    os << "  return v;\n}\n";
  }
  for (ISA::EnumType enumType : enums) {
    std::string t = typeName(enumType), n = coderName(enumType);
    os << attrs << "void enc_" << n << "(uint64_t **p, " << t
       << " v) { *(*p)++ = v; }\n";
    os << attrs << t << " dec_" << n << "(const uint64_t **p) { return (" << t
       << ")next(p); }\n";
  }
  for (Type type : aggregates) {
    std::string t = typeName(type), n = coderName(type);
    os << attrs << "void enc_" << n << "(uint64_t **p, " << t << " v) {\n";
    std::string dec;
    if (auto array = llvm::dyn_cast<hw::ArrayType>(type)) {
      std::string e = coderName(array.getElementType());
      os << "  for (int i = 0; i < " << array.getNumElements() << "; ++i) enc_"
         << e << "(p, v.e[i]);\n";
      dec = "  for (int i = 0; i < " + std::to_string(array.getNumElements()) +
            "; ++i) v.e[i] = dec_" + e + "(p);\n";
    } else {
      for (auto field : llvm::cast<hw::StructType>(type).getElements()) {
        std::string f = identifier(field.name.getValue());
        os << "  enc_" << coderName(field.type) << "(p, v." << f << ");\n";
        dec += "  v." + f + " = dec_" + coderName(field.type) + "(p);\n";
      }
    }
    os << "}\n";
    os << attrs << t << " dec_" << n << "(const uint64_t **p) {\n  " << t
       << " v = {0};\n"
       << dec << "  return v;\n}\n";
  }
  os << "\n";
}

bool Emitter::emitChecks(llvm::raw_ostream &os) {
  os << "// Generated by isakit. Checks of the model against the static "
        "IR.\n\n";
  os << "#include " << stringLiteral(options.header) << "\n\n";
  os << "#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n\n";
  os << "static const uint64_t *tape, *tape_end;\n";
  os << "static uint64_t journal[1 << 16];\n";
  os << "static uint64_t *entry;\n\n";
  os << "static void record(uint64_t word) {\n"
        "  if (entry == journal + sizeof journal / sizeof *journal) {\n"
        "    fprintf(stderr, \"the journal of cuts is full\\n\");\n"
        "    exit(2);\n  }\n"
        "  *entry++ = word;\n}\n\n";
  os << "static uint64_t next(const uint64_t **p) {\n"
        "  if (*p == tape_end) {\n"
        "    fprintf(stderr, \"the tape of cut results is exhausted\\n\");\n"
        "    exit(1);\n  }\n"
        "  return *(*p)++;\n}\n\n";
  os << "static int agree(const uint64_t *got, const uint64_t *want, size_t "
        "n) {\n"
        "  return memcmp(got, want, n * sizeof *got) == 0;\n}\n\n";
  emitCoders(os);

  // Each cut journals its index and the words of its arguments, and takes
  // its results from the tape.
  for (auto [k, cut] : llvm::enumerate(cuts)) {
    os << "ISAKIT_CUT_" << identifier(cut.name) << " {\n";
    os << "  (void)s;\n";
    uint64_t count = 1;
    for (Type type : cut.operands)
      count += wordsOf(type);
    os << "  uint64_t words[" << count << "], *p = words;\n";
    for (auto [i, type] : llvm::enumerate(cut.operands))
      os << "  enc_" << coderName(type) << "(&p, a" << i << ");\n";
    os << "  record(" << k << ");\n";
    os << "  record((uint64_t)(p - words));\n";
    os << "  for (uint64_t *q = words; q != p; ++q) record(*q);\n";
    if (cut.results.size() == 1)
      os << "  return dec_" << coderName(cut.results[0]) << "(&tape);\n";
    if (cut.results.size() > 1) {
      os << "  " << cutResultType(cut) << " r;\n";
      for (auto [i, type] : llvm::enumerate(cut.results))
        os << "  r.r" << i << " = dec_" << coderName(type) << "(&tape);\n";
      os << "  return r;\n";
    }
    os << "}\n\n";
  }

  std::mt19937_64 random(options.seed);
  EvaluatorOptions evaluatorOptions;
  Machine machine(module, evaluatorOptions, llvm::nulls(), err);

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
    unsigned w = type.getIntOrFloatBitWidth();
    APInt bits(w, 0);
    for (unsigned i = 0; i < w; ++i)
      if (random() & 1)
        bits.setBit(i);
    return w == 1 ? RuntimeValue::boolean(bits[0]) : RuntimeValue::bits(bits);
  };
  auto words = [](ArrayRef<uint64_t> ws) {
    std::string text = "{";
    for (auto [i, w] : llvm::enumerate(ws))
      text += (i ? ", " : "") + std::to_string(w) + "ull";
    return text + (ws.empty() ? "0}" : "}");
  };

  const unsigned total = iface->roots.empty() ? 0 : options.checks;
  for (unsigned trial = 0; trial < total; ++trial) {
    func::FuncOp func = iface->roots[trial % iface->roots.size()];
    SmallVector<RuntimeValue> args;
    APInt instruction(iface->window, 0);
    if (std::optional<Encoding> encoding = encodingOf(func))
      instruction = encoding->value;
    std::string setup;
    for (unsigned i = 0; i < func.getNumArguments(); ++i) {
      Type type = func.getArgumentTypes()[i];
      RuntimeValue v = draw(type);
      if (auto range = func.getArgAttrOfType<ArrayAttr>(i, "isa.range")) {
        APInt lo = llvm::cast<isakit::ap::IntAttr>(range[0]).getValue();
        APInt hi = llvm::cast<isakit::ap::IntAttr>(range[1]).getValue();
        unsigned w = type.getIntOrFloatBitWidth();
        unsigned wide = std::max({lo.getBitWidth(), hi.getBitWidth(), 64u}) + 2;
        APInt span = hi.sext(wide) - lo.sext(wide) + 1;
        uint64_t size = span.getActiveBits() > 63 ? 0 : span.getZExtValue();
        APInt offset(wide, size ? random() % size : random());
        v = RuntimeValue::bits((lo.sext(wide) + offset).trunc(w));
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
        continue;
      }
      if (name.consume_front("impdef:")) {
        setup += "  s.impdef." + identifier(name) + " = " +
                 valueLiteral(v, type) + ";\n";
        continue;
      }
      if (name.starts_with("argument:")) {
        setup += "  a." + leafField(func, name) + " = " + valueLiteral(v, type) +
                 ";\n";
        continue;
      }
      const Place &place = iface->placeOf(name);
      Type field = iface->typeAt(place);
      std::string target = "s." + place.field;
      if (place.index)
        target += ".e[" + std::to_string(*place.index) + "]";
      std::string value = valueLiteral(v, type);
      if (field != type)
        value = valueLiteral(
            RuntimeValue::bits(v.getBits().sext(field.getIntOrFloatBitWidth())),
            field);
      setup += "  " + target + " = " + value + ";\n";
    }

    SmallVector<uint64_t> answers, journal;
    machine.setCallHook(
        [&](StringRef, ArrayRef<RuntimeValue> values,
            Operation *op) -> std::optional<SmallVector<RuntimeValue>> {
          auto cut = cast<ISA::CutOp>(op);
          size_t index = cutsByName[cutName(cut)];
          const Cut &c = cuts[index];
          SmallVector<uint64_t> operands;
          for (auto [i, pair] :
               llvm::enumerate(llvm::zip(values, cut.getArgs()))) {
            auto [v, arg] = pair;
            encodeWords(widenValue(v, arg.getType(), c.operands[i]),
                        c.operands[i], operands);
          }
          journal.push_back(index);
          journal.push_back(operands.size());
          journal.append(operands.begin(), operands.end());
          SmallVector<RuntimeValue> results;
          for (auto [i, t] : llvm::enumerate(op->getResultTypes())) {
            results.push_back(draw(t));
            encodeWords(widenValue(results.back(), t, c.results[i]),
                        c.results[i], answers);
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
    std::string word = iface->window == 32
                           ? std::to_string(instruction.getZExtValue()) + "u"
                           : literal(instruction);
    bool typed = takesArguments(func);
    std::string call = typed ? rootName(func) + "(&s, &a, &out)"
                             : rootName(func) + "(&s, " + word + ")";
    if (!typed && takesInstruction(func)) {
      for (func::FuncOp other : iface->roots) {
        std::optional<Encoding> encoding = encodingOf(other);
        if (!encoding || !encoding->matches(instruction))
          continue;
        if (other.getSymName() == func.getSymName())
          call = "isakit_step(&s, " + word + ")";
        break;
      }
    }

    os << "static int check" << trial << "(void) {\n";
    os << "  static struct isakit_state s;\n";
    os << "  memset(&s, 0, sizeof s);\n";
    if (typed) {
      os << "  struct " << rootName(func) << "_args a;\n";
      os << "  struct " << rootName(func) << "_result out;\n";
      os << "  memset(&a, 0, sizeof a);\n";
      os << "  memset(&out, 0, sizeof out);\n";
    }
    os << setup;
    os << "  static const uint64_t answers[] = " << words(answers) << ";\n";
    os << "  static const uint64_t journaled[] = " << words(journal) << ";\n";
    os << "  tape = answers;\n  tape_end = answers + " << answers.size()
       << ";\n  entry = journal;\n";
    os << "  isakit_outcome r = " << call << ";\n";
    os << "  int ok = r == ISAKIT_OUTCOME_" << identifier(outcome) << ";\n";
    os << "  if (!ok) fprintf(stderr, \"outcome %s\\n\", r < "
          "ISAKIT_OUTCOME_COUNT ? isakit_outcome_names[r] : \"invalid\");\n";
    for (unsigned i = 1; i < func.getNumResults(); ++i) {
      const RuntimeValue &v = result.results[i];
      if (v.isUnspecified())
        continue;
      Type type = func.getResultTypes()[i];
      StringRef name =
          func.getResultAttrOfType<StringAttr>(i, "isa.output").getValue();
      std::string actual, label;
      SmallVector<uint64_t> expected;
      if (name.consume_front("payload:")) {
        if (outcome != ("Exception_" + name).str())
          continue;
        actual = "s.payload." + identifier(name);
        label = "payload." + identifier(name);
        encodeWords(v, type, expected);
      } else if (name == "result" || name.starts_with("result:")) {
        actual = "out." + leafField(func, name);
        label = name.str();
        encodeWords(v, type, expected);
      } else {
        const Place &place = iface->placeOf(name);
        Type field = iface->typeAt(place);
        actual = "s." + place.field;
        if (place.index)
          actual += ".e[" + std::to_string(*place.index) + "]";
        label = StringRef(actual).drop_front(2).str();
        if (field != type) {
          encodeWords(RuntimeValue::bits(
                          v.getBits().sext(field.getIntOrFloatBitWidth())),
                      field, expected);
          type = field;
        } else {
          encodeWords(v, type, expected);
        }
      }
      os << "  {\n";
      os << "    static const uint64_t want[] = " << words(expected) << ";\n";
      os << "    uint64_t got[" << std::max<size_t>(expected.size(), 1)
         << "], *p = got;\n";
      os << "    enc_" << coderName(type) << "(&p, " << actual << ");\n";
      os << "    if (!agree(got, want, " << expected.size()
         << ")) { ok = 0; fprintf(stderr, \"output " << label
         << "\\n\"); }\n";
      os << "  }\n";
    }
    os << "  if ((size_t)(entry - journal) != " << journal.size()
       << " || !agree(journal, journaled, " << journal.size()
       << ")) { ok = 0; fprintf(stderr, \"journal of cuts\\n\"); }\n";
    os << "  if (!ok) fprintf(stderr, \"check " << trial << " of "
       << func.getSymName() << " failed\\n\");\n";
    os << "  return ok;\n}\n\n";
  }
  os << "int main(void) {\n  int passed = 0;\n";
  for (unsigned trial = 0; trial < total; ++trial)
    os << "  passed += check" << trial << "();\n";
  os << "  printf(\"%d of " << total << " checks passed\\n\", passed);\n";
  os << "  return passed != " << total << ";\n}\n";
  return !hadError;
}

LogicalResult isakit::c::emit(ModuleOp module, const EmitOptions &options,
                              Files &files, llvm::raw_ostream &err) {
  return Emitter(module, options, err).run(files);
}
