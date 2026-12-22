//===- Configured.cpp - Calls decided by a configuration ------------------===//

#include "Configured.h"
#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/AP/Arith.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"

#include "circt/Dialect/HW/HWTypes.h"
#include "llvm/ADT/StringExtras.h"

using namespace mlir;
using namespace isakit::spec;
namespace ap = isakit::ap;
namespace var = isakit::var;
namespace ISA = isakit::isa;
namespace num = isakit::ap::num;
using llvm::APInt;

StringRef isakit::spec::baseName(StringRef symbol) {
  StringRef name = symbol.split('-').first;
  // The importer of the Intel specification tags each function with a
  // number after a dot.
  auto [stem, tag] = name.rsplit('.');
  if (!tag.empty() && tag != name && llvm::all_of(tag, llvm::isDigit))
    return stem;
  return name;
}

func::FuncOp isakit::spec::lookupFunction(ModuleOp module, StringRef name) {
  if (auto func = module.lookupSymbol<func::FuncOp>(name))
    return func;
  func::FuncOp found;
  for (auto func : module.getOps<func::FuncOp>()) {
    if (baseName(func.getSymName()) != name)
      continue;
    if (found)
      return nullptr;
    found = func;
  }
  return found;
}

/// Parses an integer in decimal, with an optional sign.
static std::optional<APInt> parseInteger(StringRef text) {
  text = text.trim();
  bool negative = text.consume_front("-");
  APInt value;
  if (text.getAsInteger(10, value))
    return std::nullopt;
  value = value.zext(value.getBitWidth() + 1);
  return num::normalize(negative ? -value : value);
}

std::optional<RuntimeValue> isakit::spec::parseValue(StringRef text, Type type,
                                                     const RuntimeValue *like) {
  text = text.trim();
  if (llvm::isa<ap::BitsType>(type)) {
    if (llvm::any_of(text, [](char c) { return c != '0' && c != '1'; }))
      return std::nullopt;
    if (like && like->getKind() == RuntimeValue::Kind::Bits &&
        like->getBits().getBitWidth() != text.size())
      return std::nullopt;
    if (text.empty())
      return RuntimeValue::bits(APInt::getZeroWidth());
    return RuntimeValue::bits(APInt(text.size(), text, 2));
  }
  if (llvm::isa<ap::IntType>(type)) {
    if (std::optional<APInt> value = parseInteger(text))
      return RuntimeValue::integer(*value);
    return std::nullopt;
  }
  if (type.isInteger(1)) {
    if (text == "true" || text == "TRUE")
      return RuntimeValue::boolean(true);
    if (text == "false" || text == "FALSE")
      return RuntimeValue::boolean(false);
    return std::nullopt;
  }
  if (auto enumType = llvm::dyn_cast<ISA::EnumType>(type))
    if (std::optional<unsigned> index = enumType.getLabelIndex(text))
      return RuntimeValue::label(*index);
  // The empty structure is the unit value of Sail.
  if (auto structType = llvm::dyn_cast<circt::hw::StructType>(type))
    if (structType.getElements().empty() && text == "()")
      return RuntimeValue::aggregate({});
  return std::nullopt;
}

std::optional<BitPattern> isakit::spec::parsePattern(StringRef text, Type type,
                                                     const RuntimeValue *like) {
  text = text.trim();
  if (!llvm::isa<ap::BitsType>(type) || !text.contains('x') ||
      llvm::any_of(text,
                   [](char c) { return c != '0' && c != '1' && c != 'x'; }))
    return std::nullopt;
  if (like && like->getKind() == RuntimeValue::Kind::Bits &&
      like->getBits().getBitWidth() != text.size())
    return std::nullopt;
  unsigned width = text.size();
  BitPattern pattern{APInt(width, 0), APInt(width, 0)};
  for (unsigned i = 0; i < width; ++i) {
    char c = text[width - 1 - i];
    if (c == 'x')
      continue;
    pattern.mask.setBit(i);
    if (c == '1')
      pattern.value.setBit(i);
  }
  return pattern;
}

std::optional<SmallVector<unsigned>>
isakit::spec::parseLabels(StringRef text, Type type) {
  auto enumType = llvm::dyn_cast<ISA::EnumType>(type);
  if (!enumType || !text.contains('|'))
    return std::nullopt;
  SmallVector<StringRef> parts;
  text.split(parts, '|');
  SmallVector<unsigned> labels;
  for (StringRef part : parts) {
    std::optional<unsigned> index = enumType.getLabelIndex(part.trim());
    if (!index)
      return std::nullopt;
    labels.push_back(*index);
  }
  llvm::sort(labels);
  labels.erase(llvm::unique(labels), labels.end());
  if (labels.size() < 2)
    return std::nullopt;
  return labels;
}

bool isakit::spec::matchesPattern(const RuntimeValue &value,
                                  const BitPattern &pattern) {
  return value.getKind() == RuntimeValue::Kind::Bits &&
         value.getBits().getBitWidth() == pattern.mask.getBitWidth() &&
         (value.getBits() & pattern.mask) == pattern.value;
}

ConfiguredCall isakit::spec::decideCall(const Config &config,
                                        func::FuncOp callee,
                                        ArrayRef<const RuntimeValue *> args) {
  ConfiguredCall decision;
  StringRef name = baseName(callee.getSymName());
  if (llvm::is_contained(config.cuts, name)) {
    decision.kind = ConfiguredCall::Kind::Cut;
    return decision;
  }
  if (name == "IsFeatureImplemented" && args.size() == 1 && args[0] &&
      args[0]->getKind() == RuntimeValue::Kind::Label) {
    auto enumType =
        llvm::dyn_cast<ISA::EnumType>(callee.getArgumentTypes().front());
    if (!enumType)
      return decision;
    StringRef feature =
        llvm::cast<StringAttr>(enumType.getLabels()[args[0]->getLabel()])
            .getValue();
    auto it = config.features.find(feature);
    decision.kind = ConfiguredCall::Kind::Value;
    decision.value = RuntimeValue::boolean(
        it == config.features.end() ? config.defaultFeature : it->second);
    return decision;
  }
  if (name.starts_with("ImpDef") && name != "ImpDef" && !args.empty() &&
      args.back() && args.back()->getKind() == RuntimeValue::Kind::String) {
    std::string choice = args.back()->getString().str();
    Type result = callee.getResultTypes().empty()
                      ? Type()
                      : callee.getResultTypes().front();
    auto it = config.impdef.find(choice);
    if (it == config.impdef.end()) {
      decision.kind = ConfiguredCall::Kind::Choice;
      decision.choice = choice;
      return decision;
    }
    decision.kind = ConfiguredCall::Kind::Invalid;
    decision.choice = choice;
    if (std::optional<RuntimeValue> value = parseValue(it->second, result)) {
      decision.kind = ConfiguredCall::Kind::Value;
      decision.value = *value;
    }
    return decision;
  }
  auto override = callee->getAttrOfType<StringAttr>("isa.override");
  if (override && override.getValue() == "impdef" &&
      callee.getNumResults() == 1) {
    auto it = config.impdef.find(name);
    if (it != config.impdef.end()) {
      decision.kind = ConfiguredCall::Kind::Invalid;
      decision.choice = name.str();
      if (std::optional<RuntimeValue> value =
              parseValue(it->second, callee.getResultTypes().front())) {
        decision.kind = ConfiguredCall::Kind::Value;
        decision.value = *value;
      }
    }
  }
  return decision;
}

std::optional<SmallVector<RuntimeValue>>
isakit::spec::configuredValue(const Config &config, func::FuncOp callee,
                              ArrayRef<RuntimeValue> args,
                              std::string *problem) {
  if (!callee)
    return std::nullopt;
  SmallVector<const RuntimeValue *> statics;
  for (const RuntimeValue &arg : args)
    statics.push_back(&arg);
  ConfiguredCall decision = decideCall(config, callee, statics);
  if (problem && decision.kind == ConfiguredCall::Kind::Choice)
    *problem = "implementation choice \"" + decision.choice +
               "\" needs a value in the configuration";
  if (problem && decision.kind == ConfiguredCall::Kind::Invalid)
    *problem =
        "invalid value for implementation choice \"" + decision.choice + "\"";
  if (problem && decision.kind == ConfiguredCall::Kind::Cut)
    *problem = "the initializer of a global calls the cut " +
               baseName(callee.getSymName()).str();
  if (decision.kind != ConfiguredCall::Kind::Value)
    return std::nullopt;
  return SmallVector<RuntimeValue>{decision.value};
}

std::optional<SmallVector<unsigned>>
isakit::spec::resolveFields(Type &type, StringRef text) {
  SmallVector<unsigned> path;
  StringRef rest = text;
  while (!rest.empty()) {
    if (rest.consume_front(".")) {
      size_t next = rest.find_first_of(".[");
      StringRef field = rest.substr(0, next);
      rest = next == StringRef::npos ? "" : rest.substr(next);
      auto structType = llvm::dyn_cast<circt::hw::StructType>(type);
      if (!structType)
        return std::nullopt;
      std::optional<unsigned> index = structType.getFieldIndex(field);
      if (!index)
        return std::nullopt;
      path.push_back(*index);
      type = structType.getElements()[*index].type;
    } else if (rest.consume_front("[")) {
      size_t close = rest.find(']');
      unsigned index = 0;
      if (close == StringRef::npos ||
          rest.substr(0, close).getAsInteger(10, index))
        return std::nullopt;
      rest = rest.substr(close + 1);
      auto array = llvm::dyn_cast<ISA::ArrayType>(type);
      if (!array)
        return std::nullopt;
      path.push_back(index);
      type = array.getElementType();
    } else {
      return std::nullopt;
    }
  }
  return path;
}

std::string isakit::spec::formatFields(Type type, ArrayRef<unsigned> path) {
  std::string text;
  for (unsigned index : path) {
    if (auto structType = llvm::dyn_cast_or_null<circt::hw::StructType>(type)) {
      text += "." + structType.getElements()[index].name.str();
      type = structType.getElements()[index].type;
    } else {
      text += "[" + std::to_string(index) + "]";
      auto array = llvm::dyn_cast_or_null<ISA::ArrayType>(type);
      type = array ? array.getElementType() : Type();
    }
  }
  return text;
}

std::optional<StatePath> isakit::spec::resolvePath(ModuleOp module,
                                                   StringRef text) {
  size_t end = text.find_first_of(".[");
  StringRef global = text.substr(0, end);
  auto op = module.lookupSymbol<var::GlobalOp>(global);
  if (!op)
    return std::nullopt;
  StatePath result{op.getSymNameAttr(), {}, op.getType()};
  std::optional<SmallVector<unsigned>> path = resolveFields(
      result.type, end == StringRef::npos ? "" : text.substr(end));
  if (!path)
    return std::nullopt;
  result.path = std::move(*path);
  return result;
}

SmallVector<std::pair<StatePath, std::pair<APInt, APInt>>>
isakit::spec::uncheckedRanges(ModuleOp module, Machine &machine) {
  SmallVector<std::pair<StatePath, std::pair<APInt, APInt>>> result;
  auto frontend = module->getAttrOfType<StringAttr>("isa.frontend");
  if (!frontend || frontend.getValue() != "intel")
    return result;
  for (auto global : module.getOps<var::GlobalOp>())
    if (Cell *cell = machine.getGlobal(global.getSymNameAttr());
        cell && global.getKind() == var::GlobalKind::var)
      for (auto &[path, range] : cell->ranges)
        result.push_back({{global.getSymNameAttr(), SmallVector<unsigned>(path),
                           ap::IntType::get(module.getContext())},
                          range});
  return result;
}

std::optional<ArgumentPath> isakit::spec::resolveArgument(func::FuncOp root,
                                                          StringRef text) {
  size_t end = text.find_first_of(".[");
  StringRef name = text.substr(0, end);
  for (unsigned i = 0; i < root.getNumArguments(); ++i) {
    auto argName = root.getArgAttrOfType<StringAttr>(i, "isa.name");
    if (!argName || argName.getValue() != name)
      continue;
    ArgumentPath result{i, {}, root.getArgumentTypes()[i]};
    std::optional<SmallVector<unsigned>> path = resolveFields(
        result.type, end == StringRef::npos ? "" : text.substr(end));
    if (!path)
      return std::nullopt;
    result.path = std::move(*path);
    return result;
  }
  return std::nullopt;
}

std::string isakit::spec::formatArgument(func::FuncOp root,
                                         const ArgumentPath &path) {
  auto name = root.getArgAttrOfType<StringAttr>(path.index, "isa.name");
  std::string text =
      name ? name.str() : "arg" + std::to_string(path.index);
  return text + formatFields(root.getArgumentTypes()[path.index], path.path);
}

llvm::Expected<SmallVector<ArgumentShape>>
isakit::spec::argumentShapes(const Root &root, func::FuncOp source,
                             Machine &machine) {
  auto error = [&](const Twine &message) {
    return llvm::createStringError("root " + root.name + " " + message);
  };
  auto name = source->getAttrOfType<FlatSymbolRefAttr>("isa.arguments");
  auto shapes = name ? source->getParentOfType<ModuleOp>()
                           .lookupSymbol<func::FuncOp>(name.getAttr())
                     : nullptr;
  if (!shapes)
    return error("takes arguments whose shapes the frontend does not give");
  for (auto &[path, text] : root.arguments)
    if (!resolveArgument(source, path))
      return error("has no argument " + path);
  SmallVector<RuntimeValue> parameters;
  for (unsigned i = 0; i < source.getNumArguments(); ++i) {
    if (!source.getArgAttr(i, "isa.parameter"))
      continue;
    std::string parameter =
        formatArgument(source, {i, {}, source.getArgumentTypes()[i]});
    std::optional<RuntimeValue> value;
    for (auto &[path, text] : root.arguments)
      if (path == parameter)
        value = parseValue(text, source.getArgumentTypes()[i]);
    if (!value)
      return error("needs an integer value of its parameter " + parameter +
                   " in the configuration");
    parameters.push_back(std::move(*value));
  }
  SmallVector<SmallVector<IntegerBounds>> bounds;
  CallResult result = machine.call(shapes, parameters, bounds);
  if (result.outcome == Outcome::DynamicError)
    return error(parameters.empty()
                     ? "has an argument whose type has no value"
                     : "has a parameter whose value its type does not allow, "
                       "or an argument whose type has no value");
  if (result.outcome != Outcome::Exit || result.exception ||
      result.results.size() != source.getNumArguments())
    return error("has arguments whose shapes cannot be evaluated");
  SmallVector<ArgumentShape> arguments;
  for (auto [value, integers] : llvm::zip(result.results, bounds))
    arguments.push_back({std::move(value), std::move(integers)});
  return std::move(arguments);
}

/// Parses the range of an integer, or a value as a range of one value.
static std::optional<IntegerRange> parseRange(StringRef text) {
  auto [low, high] = text.split("..");
  std::optional<APInt> lo = parseInteger(low);
  std::optional<APInt> hi = text.contains("..") ? parseInteger(high) : lo;
  if (!lo || !hi || num::compare(*lo, *hi) > 0)
    return std::nullopt;
  return IntegerRange(*lo, *hi);
}

llvm::Expected<std::optional<IntegerRange>>
isakit::spec::argumentRange(const ArgumentShape &argument,
                            ArrayRef<unsigned> path, const std::string *text) {
  // The bounds of the type, as separate intervals in order.
  SmallVector<IntegerRange> allowed, merged;
  for (const IntegerBounds &bounds : argument.integers)
    if (ArrayRef(bounds.path) == path)
      allowed = bounds.intervals;
  llvm::sort(allowed, [](const IntegerRange &a, const IntegerRange &b) {
    return num::compare(a.first, b.first) < 0;
  });
  for (const IntegerRange &i : allowed) {
    if (merged.empty() ||
        num::compare(i.first,
                     num::add(merged.back().second, num::integer(1))) > 0)
      merged.push_back(i);
    else if (num::compare(i.second, merged.back().second) > 0)
      merged.back().second = i.second;
  }
  if (!text) {
    if (merged.size() == 1)
      return merged.front();
    return std::nullopt;
  }
  std::optional<IntegerRange> range = parseRange(*text);
  if (!range)
    return llvm::createStringError("has the invalid value " + *text);
  if (merged.empty() || llvm::any_of(merged, [&](const IntegerRange &i) {
        return num::compare(i.first, range->first) <= 0 &&
               num::compare(range->second, i.second) <= 0;
      }))
    return range;
  std::string intervals;
  for (const IntegerRange &i : merged) {
    intervals += (intervals.empty() ? "" : ", ") + toString(i.first, 10, true);
    if (num::compare(i.first, i.second) != 0)
      intervals += " .. " + toString(i.second, 10, true);
  }
  return llvm::createStringError("cannot be " + *text +
                                 ", since its type allows " + intervals);
}

bool isakit::spec::takesUnit(func::FuncOp root) {
  if (root.getNumArguments() != 1)
    return false;
  auto unit =
      llvm::dyn_cast<circt::hw::StructType>(root.getArgumentTypes().front());
  return unit && unit.getElements().empty();
}

bool isakit::spec::fitsLeaf(const RuntimeValue &base, ArrayRef<unsigned> path,
                            const RuntimeValue &pin) {
  RuntimeValue leaf = base;
  for (unsigned index : path) {
    if (leaf.getKind() != RuntimeValue::Kind::Aggregate ||
        index >= leaf.getElements().size())
      return true;
    leaf = leaf.getElements()[index];
  }
  return leaf.getKind() != RuntimeValue::Kind::Bits ||
         pin.getKind() != RuntimeValue::Kind::Bits ||
         leaf.getBits().getBitWidth() == pin.getBits().getBitWidth();
}

RuntimeValue isakit::spec::withPinnedLeaf(const RuntimeValue &base, Type type,
                                          ArrayRef<unsigned> path,
                                          const RuntimeValue &leaf) {
  if (path.empty())
    return leaf;
  RuntimeValue copy = base;
  Type element;
  if (auto structType = llvm::dyn_cast<circt::hw::StructType>(type)) {
    if (path.front() >= structType.getElements().size())
      return base;
    element = structType.getElements()[path.front()].type;
    if (copy.getKind() != RuntimeValue::Kind::Aggregate)
      copy = RuntimeValue::aggregate(
          Elements(structType.getElements().size(), RuntimeValue()));
  } else if (auto array = llvm::dyn_cast<ISA::ArrayType>(type)) {
    element = array.getElementType();
    if (copy.getKind() != RuntimeValue::Kind::Aggregate)
      return base;
  } else {
    return base;
  }
  Elements &elements = copy.getMutableElements();
  if (path.front() >= elements.size())
    return base;
  elements[path.front()] =
      withPinnedLeaf(elements[path.front()], element, path.drop_front(), leaf);
  return copy;
}

std::string isakit::spec::formatPath(ModuleOp module, const StatePath &path) {
  auto op = module.lookupSymbol<var::GlobalOp>(path.global);
  return path.global.str() +
         formatFields(op ? op.getType() : Type(), path.path);
}
