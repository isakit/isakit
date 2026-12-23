//===- Interface.cpp - The interface of residual functions ----------------===//
//
// Collects the globals that the residual functions read and write from their
// isa.input and isa.output attributes and assigns each a place in a state
// shared by all roots. A global structure becomes a nested structure of the
// state, and an array becomes one field when its length is known.
//
//===----------------------------------------------------------------------===//

#include "isakit/Model/Model.h"

#include "isakit/Dialect/AP/AP.h"

#include "circt/Dialect/HW/HWTypes.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringSet.h"

using namespace mlir;
using namespace isakit::model;
namespace ISA = isakit::isa;
namespace hw = circt::hw;
using llvm::APInt;

unsigned isakit::model::indexWidth(uint64_t length) {
  return llvm::Log2_64_Ceil(length);
}

bool isakit::model::takesInstruction(func::FuncOp func) {
  if (func->hasAttr("isa.encoding"))
    return true;
  for (unsigned i = 0; i < func.getNumArguments(); ++i)
    if (auto name = func.getArgAttrOfType<StringAttr>(i, "isa.input"))
      if (name.getValue().starts_with("encoding["))
        return true;
  return false;
}

bool isakit::model::takesArguments(func::FuncOp func) {
  return func->hasAttr("isa.typed");
}

/// Returns the mask and the value of the fixed bits of a pattern.
static std::pair<APInt, APInt> patternBits(StringRef pattern) {
  unsigned width = pattern.size();
  APInt mask(width, 0), value(width, 0);
  for (unsigned bit = 0; bit < width; ++bit) {
    char c = pattern[width - 1 - bit];
    if (c != 'x')
      mask.setBit(bit);
    if (c == '1')
      value.setBit(bit);
  }
  return {mask, value};
}

std::optional<Encoding> isakit::model::encodingOf(func::FuncOp func) {
  auto pattern = func->getAttrOfType<StringAttr>("isa.encoding");
  if (!pattern)
    return std::nullopt;
  auto [mask, value] = patternBits(pattern.getValue());
  Encoding encoding{mask, value, {}};
  if (auto exclude = func->getAttrOfType<ArrayAttr>("isa.exclude"))
    for (Attribute e : exclude)
      encoding.exclude.push_back(patternBits(cast<StringAttr>(e).getValue()));
  return encoding;
}

std::string isakit::model::cutName(ISA::CutOp cut) {
  std::string name = cut.getCallee().str();
  if (cut.getSetter())
    name += "_set";
  if (std::optional<ArrayRef<int64_t>> parameters = cut.getParameters())
    for (int64_t p : *parameters)
      name += p < 0 ? "_m" + std::to_string(-p) : "_" + std::to_string(p);
  return name;
}

const Place &Interface::placeOf(StringRef name) const {
  name.consume_front("global:");
  auto it = places.find(name);
  assert(it != places.end() && "not a global of any root");
  return it->second;
}

Type Interface::typeAt(const Place &place) const {
  const StateField &f = field(place.field);
  if (!place.index)
    return f.type;
  return llvm::cast<hw::ArrayType>(f.type).getElementType();
}

/// A global of an input or output, before it is assigned a field.
struct Interface::Entry {
  std::string path;
  /// The path without the index of an element of an array.
  std::string base;
  std::optional<uint64_t> index;
  /// The length of the array of an element, from isa.length.
  std::optional<uint64_t> length;
  Type type;
  std::optional<Bounds> range;
};

class Interface::Builder {
public:
  Builder(ModuleOp module, const Naming &naming, FailFn fail)
      : module(module), naming(naming), failFn(std::move(fail)) {}

  FailureOr<Interface> run();

private:
  ModuleOp module;
  const Naming &naming;
  FailFn failFn;
  bool hadError = false;
  Interface result;

  std::vector<Entry> entries;
  /// The access paths of the parts of global paths, by those parts.
  llvm::StringMap<std::string> fieldOfKey;
  /// The names used in each nested structure, by its access path.
  llvm::StringMap<llvm::StringSet<>> namesAt;
  llvm::StringSet<> interiorSet;
  llvm::StringSet<> outcomeSet;
  /// The types of the paths that isa.state declares.
  llvm::StringMap<Type> declared;
  /// The globals of the roots that isa.state does not declare.
  std::vector<std::string> undeclared;

  bool fail(Location loc, const Twine &message) {
    hadError = true;
    failFn(loc, message);
    return false;
  }
  void collectOutcomes(Type type);
  bool collectDeclared();
  void collectState(func::FuncOp func);
  std::string fieldFor(ArrayRef<std::pair<std::string, std::string>> parts);
  LogicalResult assignFields();
};

void Interface::Builder::collectOutcomes(Type type) {
  if (auto enumType = llvm::dyn_cast<ISA::EnumType>(type)) {
    if (enumType.getName().getValue() == "Outcome")
      for (Attribute label : enumType.getLabels())
        outcomeSet.insert(llvm::cast<StringAttr>(label).getValue());
    return;
  }
  if (auto array = llvm::dyn_cast<hw::ArrayType>(type)) {
    collectOutcomes(array.getElementType());
    return;
  }
  if (auto structType = llvm::dyn_cast<hw::StructType>(type))
    for (auto field : structType.getElements())
      collectOutcomes(field.type);
}

/// Adds the state that the module declares in isa.state.
bool Interface::Builder::collectDeclared() {
  auto state = module->getAttrOfType<ArrayAttr>("isa.state");
  if (!state)
    return true;
  result.declared = true;
  for (Attribute attr : state) {
    auto entry = dyn_cast<DictionaryAttr>(attr);
    auto path = entry ? entry.getAs<StringAttr>("path") : StringAttr();
    auto type = entry ? entry.getAs<TypeAttr>("type") : TypeAttr();
    if (!path || !type || path.getValue().contains('['))
      return fail(module.getLoc(), "invalid entry of isa.state");
    std::optional<Bounds> range;
    if (auto bounds = entry.getAs<ArrayAttr>("range"))
      range = {llvm::cast<isakit::ap::IntAttr>(bounds[0]).getValue(),
               llvm::cast<isakit::ap::IntAttr>(bounds[1]).getValue()};
    declared[path] = type.getValue();
    entries.push_back({path.str(), path.str(), std::nullopt, std::nullopt,
                       type.getValue(), range});
  }
  return true;
}

void Interface::Builder::collectState(func::FuncOp func) {
  auto add = [&](StringRef name, Type type, ArrayAttr range,
                 IntegerAttr length) {
    if (!name.consume_front("global:"))
      return;
    Entry entry{name.str(),   name.str(), std::nullopt,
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
    if (result.declared && !declared.count(entry.base)) {
      if (!llvm::is_contained(undeclared, entry.base))
        undeclared.push_back(entry.base);
      return;
    }
    entries.push_back(std::move(entry));
  };
  for (unsigned i = 0; i < func.getNumArguments(); ++i) {
    auto name = func.getArgAttrOfType<StringAttr>(i, "isa.input");
    if (!name || !(name.getValue().starts_with("encoding[") ||
                   name.getValue().starts_with("impdef:") ||
                   name.getValue().starts_with("global:") ||
                   name.getValue().starts_with("argument:"))) {
      fail(func.getLoc(), "argument " + Twine(i) + " of " + func.getSymName() +
                              " has no valid isa.input");
      return;
    }
    add(name.getValue(), func.getArgumentTypes()[i],
        func.getArgAttrOfType<ArrayAttr>(i, "isa.range"),
        func.getArgAttrOfType<IntegerAttr>(i, "isa.length"));
  }
  for (unsigned i = 0; i < func.getNumResults(); ++i) {
    auto name = func.getResultAttrOfType<StringAttr>(i, "isa.output");
    if (!name || !(name.getValue() == "outcome" ||
                   name.getValue().starts_with("payload:") ||
                   name.getValue().starts_with("global:") ||
                   name.getValue() == "result" ||
                   name.getValue().starts_with("result:"))) {
      fail(func.getLoc(), "result " + Twine(i) + " of " + func.getSymName() +
                              " has no valid isa.output");
      return;
    }
    add(name.getValue(), func.getResultTypes()[i], {},
        func.getResultAttrOfType<IntegerAttr>(i, "isa.length"));
    StringRef payload = name.getValue();
    if (payload.consume_front("payload:")) {
      auto [it, inserted] =
          result.payloads.insert({payload, func.getResultTypes()[i]});
      if (!inserted && it->second != func.getResultTypes()[i])
        fail(func.getLoc(), "the payload of " + payload +
                                " has different types in different roots");
    }
  }
}

/// Returns the access path of a global path given as its parts, each a key
/// and the name it should have, nesting a structure for every part but the
/// last. Each part gets a name unique in its structure.
std::string Interface::Builder::fieldFor(
    ArrayRef<std::pair<std::string, std::string>> parts) {
  std::string key, access;
  for (auto [i, part] : llvm::enumerate(parts)) {
    key += (i ? "." : "") + part.first;
    auto it = fieldOfKey.find(key);
    if (it != fieldOfKey.end()) {
      access = it->second;
      continue;
    }
    llvm::StringSet<> &used = namesAt[access];
    auto taken = [&](const std::string &n) {
      return used.contains(n) || naming.reserved(access, n);
    };
    std::string unique = naming.identifier(part.second);
    for (unsigned k = 1; taken(unique); ++k)
      unique = naming.identifier(part.second + "_" + std::to_string(k));
    used.insert(unique);
    access = access.empty() ? unique : access + "." + unique;
    fieldOfKey[key] = access;
  }
  for (size_t n = access.find('.'); n != std::string::npos;
       n = access.find('.', n + 1))
    if (interiorSet.insert(access.substr(0, n)).second)
      result.interiors.push_back(access.substr(0, n));
  if (!result.fieldIndex.count(access)) {
    result.fieldIndex[access] = result.fields.size();
    result.fields.push_back({access, Type(), std::nullopt});
  }
  return access;
}

/// Assigns a field to every global path. The fields of a global structure
/// nest in a structure of the state. An array whose length is known, or
/// that some root accesses whole, is one field, and its elements are
/// elements of that field. An element of any other array is a field of its
/// own. A bounded integer that roots hold at different widths gets the
/// widest.
LogicalResult Interface::Builder::assignFields() {
  std::vector<StateField> &fields = result.fields;
  llvm::StringMap<unsigned> &fieldIndex = result.fieldIndex;
  llvm::StringMap<Type> whole;
  for (const Entry &entry : entries) {
    if (!entry.index && llvm::isa<hw::ArrayType>(entry.type))
      whole[entry.base] = entry.type;
    else if (entry.index && entry.length && !whole.count(entry.base))
      whole[entry.base] = hw::ArrayType::get(entry.type, *entry.length);
  }
  auto merge = [&](StateField &field, Type type,
                   const std::optional<Bounds> &range, StringRef path) {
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
  auto partsOf = [&](const Entry &entry, bool element) {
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
  for (const Entry &entry : entries) {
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
    result.places[entry.path] = Place{field, std::nullopt, 0};
  }
  for (const Entry &entry : entries) {
    if (!entry.index || !whole.count(entry.base))
      continue;
    std::string field = fieldFor(partsOf(entry, false));
    auto array = llvm::cast<hw::ArrayType>(fields[fieldIndex[field]].type);
    if (*entry.index >= array.getNumElements()) {
      fail(module.getLoc(),
           "the element " + entry.path + " lies outside its array");
      return failure();
    }
    if (array.getElementType() != entry.type) {
      fail(module.getLoc(), "the element " + entry.path +
                                " has a different type than its array");
      return failure();
    }
    result.places[entry.path] =
        Place{field, entry.index, indexWidth(array.getNumElements())};
  }
  for (const auto &entry : declared)
    if (fields[fieldIndex[result.places[entry.getKey()].field]].type !=
        entry.getValue()) {
      fail(module.getLoc(), "the global " + entry.getKey() +
                                " does not have its declared type in every "
                                "root");
      return failure();
    }
  for (const std::string &interior : result.interiors)
    if (fieldIndex.count(interior)) {
      fail(module.getLoc(),
           "the state path " + interior + " is both a value and a structure");
      return failure();
    }
  return success();
}

FailureOr<Interface> Interface::Builder::run() {
  std::optional<unsigned> window;
  if (!collectDeclared())
    return failure();
  for (auto func : module.getOps<func::FuncOp>()) {
    result.roots.push_back(func);
    if (auto pattern = func->getAttrOfType<StringAttr>("isa.encoding")) {
      unsigned width = pattern.getValue().size();
      if (width == 0 || width % 8 != 0) {
        fail(func.getLoc(), "the encoding of " + func.getSymName() +
                                " is not a window of whole bytes");
        return failure();
      }
      if (window && *window != width) {
        fail(func.getLoc(), "the encoding of " + func.getSymName() +
                                " does not have the window of the other roots");
        return failure();
      }
      window = width;
    }
    func.walk([&](Operation *op) {
      for (Type t : op->getResultTypes())
        collectOutcomes(t);
      for (Region &region : op->getRegions())
        for (Block &block : region)
          for (Type t : block.getArgumentTypes())
            collectOutcomes(t);
    });
    for (Type t : func.getArgumentTypes())
      collectOutcomes(t);
    for (Type t : func.getResultTypes())
      collectOutcomes(t);
    collectState(func);
    if (hadError)
      return failure();
  }
  if (!undeclared.empty()) {
    fail(module.getLoc(),
         "the state of the configuration leaves out globals that the roots "
         "use: " +
             llvm::join(undeclared, ", "));
    return failure();
  }
  result.window = window.value_or(32);
  // The exclusions and the encoding inputs of every root lie within the
  // window.
  for (func::FuncOp func : result.roots) {
    if (auto exclude = func->getAttrOfType<ArrayAttr>("isa.exclude"))
      for (Attribute e : exclude)
        if (cast<StringAttr>(e).getValue().size() != result.window) {
          fail(func.getLoc(), "an exclusion of " + func.getSymName() +
                                  " does not have the window of its encoding");
          return failure();
        }
    for (unsigned i = 0; i < func.getNumArguments(); ++i) {
      auto name = func.getArgAttrOfType<StringAttr>(i, "isa.input");
      StringRef range = name ? name.getValue() : "";
      if (!range.consume_front("encoding["))
        continue;
      auto [high, low] = range.drop_back().split(':');
      unsigned h = 0, l = 0;
      auto type = dyn_cast<IntegerType>(func.getArgumentTypes()[i]);
      if (high.getAsInteger(10, h) || low.getAsInteger(10, l) || l > h ||
          h >= result.window || !type || type.getWidth() != h - l + 1) {
        fail(func.getLoc(), "the input " + name.getValue() + " of " +
                                func.getSymName() +
                                " is not a range of the window");
        return failure();
      }
    }
  }
  if (failed(assignFields()))
    return failure();
  for (const auto &label : outcomeSet)
    result.outcomes.push_back(label.getKey().str());
  llvm::sort(result.outcomes);
  result.outcomes.push_back("Undecoded");
  return std::move(result);
}

FailureOr<Interface> Interface::get(ModuleOp module, const Naming &naming,
                                    FailFn fail) {
  return Builder(module, naming, std::move(fail)).run();
}
