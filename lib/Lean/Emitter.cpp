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
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Specialize/Evaluator.h"
#include "isakit/Support/Version.h"

#include "circt/Dialect/Comb/CombOps.h"
#include "circt/Dialect/HW/HWOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/StringSet.h"

#include <random>

using namespace mlir;
using namespace isakit::spec;
namespace ISA = isakit::isa;
namespace comb = circt::comb;
namespace hw = circt::hw;
using isakit::lean::EmitOptions;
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

unsigned indexWidth(uint64_t length) { return llvm::Log2_64_Ceil(length); }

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

/// A field of the state, named by its access path from the state, such as
/// PSTATE.N for the field N of the nested structure PSTATE.
struct StateField {
  std::string name;
  Type type;
  /// The range of a bounded integer, from isa.range.
  std::optional<std::pair<APInt, APInt>> range;
};

/// A global of an input or output, before it is assigned a field.
struct StateEntry {
  std::string path;
  /// The path without the index of an element of an array.
  std::string base;
  std::optional<uint64_t> index;
  /// The length of the array of an element, from isa.length.
  std::optional<uint64_t> length;
  Type type;
  std::optional<std::pair<APInt, APInt>> range;
};

/// Where a global of an input or output lives in the state.
struct Place {
  std::string field;
  /// The index of an element of an array field.
  std::optional<uint64_t> index;
  unsigned indexWidth = 0;
};

/// Returns whether a root takes the instruction, which it does when it has
/// an encoding or reads bits of one.
bool takesInstruction(func::FuncOp func) {
  if (func->hasAttr("isa.encoding"))
    return true;
  for (unsigned i = 0; i < func.getNumArguments(); ++i)
    if (auto name = func.getArgAttrOfType<StringAttr>(i, "isa.input"))
      if (name.getValue().starts_with("encoding["))
        return true;
  return false;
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
  SmallVector<Type> operands;
  SmallVector<Type> results;
  /// The implementation choice of an impdef method.
  std::string choice;
};

class Emitter {
public:
  Emitter(ModuleOp module, const EmitOptions &options, llvm::raw_ostream &err)
      : module(module), options(options), err(err) {}

  LogicalResult run(ModuleOp original, llvm::raw_ostream &os);

private:
  ModuleOp module;
  const EmitOptions &options;
  llvm::raw_ostream &err;
  bool hadError = false;

  SmallVector<ISA::EnumType> enums;
  llvm::StringMap<ISA::EnumType> enumsByName;
  SmallVector<hw::StructType> structs;
  DenseMap<Type, std::string> structNames;
  SmallVector<std::string> outcomes;
  std::vector<StateEntry> entries;
  std::vector<StateField> fields;
  llvm::StringMap<unsigned> fieldIndex;
  /// The access paths of the parts of global paths, by those parts.
  llvm::StringMap<std::string> fieldOfKey;
  /// The names used in each nested structure, by its access path.
  llvm::StringMap<llvm::StringSet<>> namesAt;
  /// The access paths of the nested structures.
  std::vector<std::string> interiors;
  llvm::StringSet<> interiorSet;
  llvm::StringMap<Place> places;
  llvm::MapVector<StringRef, Type> payloads;
  SmallVector<Method> methods;
  std::map<std::string, size_t> methodsByKey;
  SmallVector<func::FuncOp> roots;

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
  LogicalResult collectState(func::FuncOp func);
  const Place &placeOf(StringRef name);
  std::string methodFor(Operation *op);
  std::string addMethod(Method method, StringRef key);
  std::string fieldFor(ArrayRef<std::pair<std::string, std::string>> parts);
  LogicalResult assignFields();
  Type fieldType(const Place &place);
  std::string rootName(func::FuncOp func);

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

  void emitDeclarations(llvm::raw_ostream &os);
  void emitStep(llvm::raw_ostream &os);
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
    if (enumType.getName().getValue() == "Outcome") {
      for (Attribute label : enumType.getLabels()) {
        std::string l = llvm::cast<StringAttr>(label).str();
        if (!llvm::is_contained(outcomes, l))
          outcomes.push_back(l);
      }
      return;
    }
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

/// Returns where a global of an input or output name lives. The place
/// stays valid until the next path is added.
const Place &Emitter::placeOf(StringRef name) {
  static const Place none;
  name.consume_front("global:");
  auto it = places.find(name);
  return it == places.end() ? none : it->second;
}

LogicalResult Emitter::collectState(func::FuncOp func) {
  auto add = [&](StringRef name, Type type, ArrayAttr range,
                 IntegerAttr length) {
    if (!name.consume_front("global:"))
      return;
    StateEntry entry{name.str(),   name.str(), std::nullopt,
                     std::nullopt, type,       std::nullopt};
    if (length)
      entry.length = length.getInt();
    if (name.ends_with("]")) {
      size_t open = name.rfind('[');
      uint64_t k = 0;
      if (name.substr(open + 1).drop_back().getAsInteger(10, k)) {
        fail(func.getLoc(), "unsupported path " + name);
        return;
      }
      entry.base = name.substr(0, open).str();
      entry.index = k;
    }
    if (StringRef(entry.base).contains('[')) {
      fail(func.getLoc(),
           "the path " + name + " has an array that is not its last part");
      return;
    }
    if (range)
      entry.range = {llvm::cast<isakit::ap::IntAttr>(range[0]).getValue(),
                     llvm::cast<isakit::ap::IntAttr>(range[1]).getValue()};
    entries.push_back(std::move(entry));
  };
  for (unsigned i = 0; i < func.getNumArguments(); ++i)
    if (auto name = func.getArgAttrOfType<StringAttr>(i, "isa.input"))
      add(name.getValue(), func.getArgumentTypes()[i],
          func.getArgAttrOfType<ArrayAttr>(i, "isa.range"),
          func.getArgAttrOfType<IntegerAttr>(i, "isa.length"));
  for (unsigned i = 0; i < func.getNumResults(); ++i)
    if (auto name = func.getResultAttrOfType<StringAttr>(i, "isa.output")) {
      add(name.getValue(), func.getResultTypes()[i], {},
          func.getResultAttrOfType<IntegerAttr>(i, "isa.length"));
      StringRef payload = name.getValue();
      if (payload.consume_front("payload:")) {
        auto [it, inserted] =
            payloads.insert({payload, func.getResultTypes()[i]});
        if (!inserted && it->second != func.getResultTypes()[i])
          fail(func.getLoc(), "the payload of " + payload +
                                  " has different types in different roots");
      }
    }
  return failure(hadError);
}

/// Returns the access path of a global path given as its parts, each a key
/// and the name it should have, nesting a structure for every part but the
/// last. Each part gets a name unique in its structure.
std::string
Emitter::fieldFor(ArrayRef<std::pair<std::string, std::string>> parts) {
  std::string key, access;
  for (auto [i, part] : llvm::enumerate(parts)) {
    key += (i ? "." : "") + part.first;
    auto it = fieldOfKey.find(key);
    if (it != fieldOfKey.end()) {
      access = it->second;
      continue;
    }
    // Valid is a declaration of State and mk the constructor of every
    // structure.
    llvm::StringSet<> &used = namesAt[access];
    auto taken = [&](const std::string &n) {
      return used.contains(n) || n == "mk" || (access.empty() && n == "Valid");
    };
    std::string unique = identifier(part.second);
    for (unsigned k = 1; taken(unique); ++k)
      unique = identifier(part.second + "_" + std::to_string(k));
    used.insert(unique);
    access = access.empty() ? unique : access + "." + unique;
    fieldOfKey[key] = access;
  }
  for (size_t n = access.find('.'); n != std::string::npos;
       n = access.find('.', n + 1))
    if (interiorSet.insert(access.substr(0, n)).second)
      interiors.push_back(access.substr(0, n));
  if (!fieldIndex.count(access)) {
    fieldIndex[access] = fields.size();
    fields.push_back({access, Type(), std::nullopt});
  }
  return access;
}

Type Emitter::fieldType(const Place &place) {
  StateField &field = fields[fieldIndex.lookup(place.field)];
  if (!place.index)
    return field.type;
  return llvm::cast<hw::ArrayType>(field.type).getElementType();
}

/// Assigns a field to every global path. The fields of a global structure
/// nest in a structure of the state. An array whose length is known, or
/// that some root accesses whole, is one field, and its elements are
/// elements of that field. An element of any other array is a field of its
/// own. A bounded integer that roots hold at different widths gets the
/// widest.
LogicalResult Emitter::assignFields() {
  llvm::StringMap<Type> whole;
  for (const StateEntry &entry : entries) {
    if (!entry.index && llvm::isa<hw::ArrayType>(entry.type))
      whole[entry.base] = entry.type;
    else if (entry.index && entry.length && !whole.count(entry.base))
      whole[entry.base] = hw::ArrayType::get(entry.type, *entry.length);
  }
  auto merge = [&](StateField &field, Type type,
                   const std::optional<std::pair<APInt, APInt>> &range,
                   StringRef path) {
    if (!field.range)
      field.range = range;
    if (!field.type || field.type == type) {
      field.type = type;
      return true;
    }
    auto a = llvm::dyn_cast<IntegerType>(field.type);
    auto b = llvm::dyn_cast<IntegerType>(type);
    if (a && b && a.getWidth() > 1 && b.getWidth() > 1) {
      if (b.getWidth() > a.getWidth())
        field.type = type;
      return true;
    }
    return fail(module.getLoc(), "the global " + path +
                                     " has different types in different "
                                     "roots");
  };
  // The parts of a path are the global, without leading underscores, and
  // its fields. An element of an array without a field of its own adds its
  // index to the last part.
  auto partsOf = [&](const StateEntry &entry, bool element) {
    SmallVector<std::pair<std::string, std::string>> parts;
    SmallVector<StringRef> names;
    StringRef(entry.base).split(names, '.');
    for (auto [i, name] : llvm::enumerate(names))
      parts.push_back({name.str(), i ? name.str() : name.ltrim('_').str()});
    if (element) {
      parts.back().first += "[" + std::to_string(*entry.index) + "]";
      parts.back().second += "_" + std::to_string(*entry.index);
    }
    return parts;
  };
  for (const StateEntry &entry : entries) {
    auto it = whole.find(entry.base);
    bool ofWhole = it != whole.end();
    if (entry.index && ofWhole) {
      std::string field = fieldFor(partsOf(entry, false));
      if (!merge(fields[fieldIndex[field]], it->second, std::nullopt,
                 entry.base))
        return failure();
      continue;
    }
    std::string field = fieldFor(partsOf(entry, entry.index.has_value()));
    if (!merge(fields[fieldIndex[field]], entry.type, entry.range, entry.path))
      return failure();
    places[entry.path] = Place{field, std::nullopt, 0};
  }
  for (const StateEntry &entry : entries) {
    if (!entry.index || !whole.count(entry.base))
      continue;
    std::string field = fieldFor(partsOf(entry, false));
    auto array = llvm::cast<hw::ArrayType>(fields[fieldIndex[field]].type);
    if (*entry.index >= array.getNumElements())
      return fail(module.getLoc(),
                  "the element " + entry.path + " lies outside its array"),
             failure();
    if (array.getElementType() != entry.type)
      return fail(module.getLoc(), "the element " + entry.path +
                                       " has a different type than its array"),
             failure();
    places[entry.path] =
        Place{field, entry.index, indexWidth(array.getNumElements())};
  }
  for (const std::string &interior : interiors)
    if (fieldIndex.count(interior))
      return fail(module.getLoc(), "the state path " + interior +
                                       " is both a value and a structure"),
             failure();
  return failure(hadError);
}

LogicalResult Emitter::collect() {
  for (auto func : module.getOps<func::FuncOp>()) {
    roots.push_back(func);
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
    if (failed(collectState(func)))
      return failure();
  }
  if (failed(assignFields()))
    return failure();
  // A root may not take the name of a generated declaration.
  llvm::StringSet<> reserved = {
      "step",   "State", "Env",       "Result",    "Outcome", "Isakit",
      "BitVec", "Bool",  "Nat",       "Int",       "List",    "Array",
      "String", "Prod",  "Inhabited", "Decidable", "Checks"};
  for (ISA::EnumType enumType : enums)
    reserved.insert(typeName(enumType));
  for (hw::StructType structType : structs)
    reserved.insert(structNames[structType]);
  for (const std::string &interior : interiors)
    reserved.insert(structureName(interior));
  for (func::FuncOp func : roots)
    if (!reserved.insert(identifier(func.getSymName())).second)
      return fail(func.getLoc(), "the root " + func.getSymName() +
                                     " has the name of a generated "
                                     "declaration or of another root"),
             failure();
  return failure(hadError);
}

/// Returns the name of a root, qualified so that local names do not hide it.
std::string Emitter::rootName(func::FuncOp func) {
  return identifier(options.ns) + "." + identifier(func.getSymName());
}

//===----------------------------------------------------------------------===//
// Methods
//===----------------------------------------------------------------------===//

std::string Emitter::methodFor(Operation *op) {
  std::string name;
  SmallVector<Type> operands, results;
  Method::Kind kind = Method::Kind::Cut;
  if (auto cut = dyn_cast<ISA::CutOp>(op)) {
    name = cut.getCallee().str();
    if (cut.getSetter())
      name += "_set";
    if (std::optional<ArrayRef<int64_t>> parameters = cut.getParameters())
      for (int64_t p : *parameters)
        name += p < 0 ? "_m" + std::to_string(-p) : "_" + std::to_string(p);
    operands.append(cut.getArgs().getTypes().begin(),
                    cut.getArgs().getTypes().end());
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
  return addMethod({kind, name, operands, results, ""}, key);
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

  if (isa<comb::AddOp, comb::XorOp>(op))
    return variadic(isa<comb::AddOp>(op) ? "+" : "^^^", "^^");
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
  line(indent + 2, "match " + operand(sw.getArg()) + " with");
  for (auto [value, region] : llvm::zip(sw.getCases(), sw.getCaseRegions())) {
    line(indent + 2, "| " + std::to_string(value) + " =>");
    if (!body(region, indent + 4))
      return false;
  }
  line(indent + 2, "| _ =>");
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
    const Place &place = placeOf(name);
    std::string value = operand(v);
    // A bounded integer narrower than its field is sign extended.
    Type field = fieldType(place);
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
              (encoded ? " (enc : BitVec 32)" : "");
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
                     {},
                     {arg.getType()},
                     name.str()},
                    "impdef " + name.str() + " " + typeName(arg.getType()));
      std::string v = fresh();
      names[arg] = v;
      line(2, "let " + v + " : " + type + " := Env." + method + " e");
      continue;
    }
    const Place &place = placeOf(name);
    if (!place.index && fieldType(place) == arg.getType()) {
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

void Emitter::emitDeclarations(llvm::raw_ostream &os) {
  for (ISA::EnumType enumType : enums) {
    os << "inductive " << typeName(enumType) << " where\n";
    for (Attribute label : enumType.getLabels())
      os << "  | " << identifier(llvm::cast<StringAttr>(label).getValue())
         << "\n";
    os << "  deriving DecidableEq, Repr, Inhabited\n\n";
  }
  llvm::sort(outcomes);
  outcomes.push_back("Undecoded");
  os << "inductive Outcome where\n";
  for (const std::string &o : outcomes)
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
  // The nested structures of the state, the deepest first, each named after
  // its access path.
  llvm::StringMap<std::string> typeOfInterior;
  llvm::StringSet<> typeNames;
  for (ISA::EnumType enumType : enums)
    typeNames.insert(typeName(enumType));
  for (hw::StructType structType : structs)
    typeNames.insert(structNames[structType]);
  SmallVector<std::string> order(interiors.begin(), interiors.end());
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
  for (const StateField &field : fields) {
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
         << (it != typeOfInterior.end()
                 ? it->second
                 : typeName(fields[fieldIndex.lookup(path)].type))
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
  for (const StateField &field : fields) {
    if (!field.range)
      continue;
    std::string v = "s." + field.name + ".toInt";
    conjuncts.push_back("(" + llvm::toString(field.range->first, 10, true) +
                        " : Int) ≤ " + v);
    conjuncts.push_back(
        v + " ≤ (" + llvm::toString(field.range->second, 10, true) + " : Int)");
  }
  os << (conjuncts.empty() ? "True" : llvm::join(conjuncts, " ∧ ")) << "\n\n";
}

void Emitter::emitStep(llvm::raw_ostream &os) {
  os << "def step {E : Type} [Env E] (s : State) (e : E) (instr : BitVec 32) "
        ": Result E :=\n";
  for (func::FuncOp func : roots) {
    auto encoding = func->getAttrOfType<StringAttr>("isa.encoding");
    if (!encoding)
      continue;
    APInt mask(32, 0), value(32, 0);
    for (unsigned bit = 0; bit < 32; ++bit) {
      char c = encoding.getValue()[31 - bit];
      if (c != 'x')
        mask.setBit(bit);
      if (c == '1')
        value.setBit(bit);
    }
    os << "  if instr &&& " << literal(mask) << " == " << literal(value)
       << " then " << rootName(func) << " s e instr else\n";
  }
  os << "  { outcome := .Undecoded, state := s, env := e }\n\n";
}

LogicalResult Emitter::run(ModuleOp original, llvm::raw_ostream &os) {
  if (failed(collect()))
    return failure();
  std::string body;
  for (func::FuncOp func : roots) {
    out.clear();
    if (!emitFunction(func))
      return failure();
    body += out;
  }
  os << "-- Generated by " << isakit::getVersion() << "\n\n";
  os << "import Isakit\n\n";
  // Unrolled loops nest deeply, and values the model does not use stay in
  // it so that it follows the static IR.
  os << "set_option maxRecDepth 100000\n";
  os << "set_option linter.unusedVariables false\n\n";
  os << "namespace " << identifier(options.ns) << "\n\n";
  emitDeclarations(os);
  os << "class Env (E : Type) where\n";
  for (const Method &m : methods) {
    os << "  " << m.name << " : E";
    if (m.kind == Method::Kind::Bits) {
      os << " → (n : Nat) → E × BitVec n\n";
      continue;
    }
    for (Type t : m.operands)
      os << " → " << typeName(t);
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
  for (auto &[name, type] : payloads)
    os << "  " << identifier("payload_" + name.str()) << " : " << typeName(type)
       << " := Inhabited.default\n";
  os << "\n";
  os << body;
  emitStep(os);
  if (options.tests && !emitTests(original, os))
    return failure();
  os << "end " << identifier(options.ns) << "\n";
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
  std::string ns = identifier(options.ns);
  os << "namespace Checks\n\n";
  os << "set_option maxHeartbeats 0 in\n";
  os << "def step (s : State) (t : Isakit.Tape) (instr : BitVec 32) : "
        "Result Isakit.Tape :=\n  "
     << "_root_." << ns << ".step s t instr\n\n";
  for (func::FuncOp func : roots) {
    bool encoded = takesInstruction(func);
    os << "set_option maxHeartbeats 0 in\n";
    os << "def " << identifier(func.getSymName())
       << " (s : State) (t : Isakit.Tape)"
       << (encoded ? " (enc : BitVec 32)" : "")
       << " : Result Isakit.Tape :=\n  _root_." << rootName(func) << " s t"
       << (encoded ? " enc" : "") << "\n\n";
  }
  os << "end Checks\n\n";

  std::mt19937_64 random(options.seed);
  EvaluatorOptions evaluatorOptions;
  Machine machine(original, evaluatorOptions, llvm::nulls(), err);
  SmallVector<func::FuncOp> functions;
  for (func::FuncOp root : roots)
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
    auto encoding = func->getAttrOfType<StringAttr>("isa.encoding");
    SmallVector<RuntimeValue> args;
    APInt instruction(32, 0);
    if (encoding)
      for (unsigned bit = 0; bit < 32; ++bit)
        if (encoding.getValue()[31 - bit] == '1')
          instruction.setBit(bit);
    llvm::MapVector<StringRef, std::string> state;
    SmallVector<std::string> impdefs;
    for (unsigned i = 0; i < func.getNumArguments(); ++i) {
      Type type = func.getArgumentTypes()[i];
      RuntimeValue v = draw(type);
      if (auto range = func.getArgAttrOfType<ArrayAttr>(i, "isa.range")) {
        APInt lo = llvm::cast<isakit::ap::IntAttr>(range[0]).getValue();
        APInt hi = llvm::cast<isakit::ap::IntAttr>(range[1]).getValue();
        unsigned width = type.getIntOrFloatBitWidth();
        unsigned wide = std::max({lo.getBitWidth(), hi.getBitWidth(), 64u}) + 2;
        APInt span = hi.sext(wide) - lo.sext(wide) + 1;
        uint64_t size = span.getActiveBits() > 63 ? 0 : span.getZExtValue();
        APInt offset(wide, size ? random() % size : random());
        v = RuntimeValue::bits((lo.sext(wide) + offset).trunc(width));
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
        const Place &place = placeOf(name);
        std::string &field = state[place.field];
        if (!place.index) {
          field = valueLiteral(widen(v, fieldType(place)), fieldType(place));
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
    std::string call = identifier(options.ns) + ".Checks." +
                       identifier(func.getSymName()) + " s t";
    if (takesInstruction(func)) {
      call += " " + literal(instruction);
      for (func::FuncOp other : roots) {
        auto pattern = other->getAttrOfType<StringAttr>("isa.encoding");
        if (!pattern)
          continue;
        bool matches = true;
        for (unsigned bit = 0; bit < 32; ++bit) {
          char c = pattern.getValue()[31 - bit];
          if (c != 'x' && (c == '1') != instruction[bit])
            matches = false;
        }
        if (!matches)
          continue;
        if (other.getSymName() == func.getSymName())
          call = identifier(options.ns) + ".Checks.step s t " +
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
      const Place &place = placeOf(name);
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
                                widen(v, fieldType(place)), fieldType(place)));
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
