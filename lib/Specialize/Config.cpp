//===- Config.cpp - Configuration of a specialization ---------------------===//

#include "isakit/Specialize/Config.h"

#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/YAMLParser.h"

using namespace isakit::spec;
namespace yaml = llvm::yaml;

namespace {

class Reader {
public:
  Reader(llvm::StringRef name, unsigned depth) : name(name), depth(depth) {}

  llvm::Error error(yaml::Node *node, const llvm::Twine &message);
  llvm::Expected<std::string> scalar(yaml::Node *node);
  llvm::Error read(yaml::MappingNode *top, Config &config);

private:
  llvm::StringRef name;
  /// The nesting depth of the includes that lead to this file.
  unsigned depth;
  llvm::SmallString<64> storage;

  llvm::Error readFeatures(yaml::Node *node, Config &config);
  llvm::Error readPairs(yaml::Node *node,
                        std::vector<std::pair<std::string, std::string>> &out);
  llvm::Error readFunction(yaml::Node *node, Config &config);
  llvm::Error readSelection(yaml::Node *node, Config &config);
  llvm::Error readList(yaml::Node *node, std::vector<std::string> &out);
  llvm::Error readSplits(yaml::Node *node, Root &root);
};

} // namespace

llvm::Error Reader::error(yaml::Node *node, const llvm::Twine &message) {
  return llvm::createStringError(llvm::inconvertibleErrorCode(),
                                 name + ": " + message);
}

llvm::Expected<std::string> Reader::scalar(yaml::Node *node) {
  auto *s = llvm::dyn_cast_or_null<yaml::ScalarNode>(node);
  if (!s)
    return error(node, "expected a scalar");
  storage.clear();
  return s->getValue(storage).str();
}

llvm::Error
Reader::readPairs(yaml::Node *node,
                  std::vector<std::pair<std::string, std::string>> &out) {
  auto *map = llvm::dyn_cast_or_null<yaml::MappingNode>(node);
  if (!map)
    return error(node, "expected a mapping");
  for (yaml::KeyValueNode &entry : *map) {
    llvm::Expected<std::string> key = scalar(entry.getKey());
    if (!key)
      return key.takeError();
    llvm::Expected<std::string> value = scalar(entry.getValue());
    if (!value)
      return value.takeError();
    out.push_back({*key, *value});
  }
  return llvm::Error::success();
}

/// Parses a boolean written as true or false.
static std::optional<bool> parseBool(llvm::StringRef text) {
  if (text == "true" || text == "TRUE")
    return true;
  if (text == "false" || text == "FALSE")
    return false;
  return std::nullopt;
}

llvm::Error Reader::readFeatures(yaml::Node *node, Config &config) {
  std::vector<std::pair<std::string, std::string>> pairs;
  if (llvm::Error e = readPairs(node, pairs))
    return e;
  for (auto &[feature, text] : pairs) {
    std::optional<bool> value = parseBool(text);
    if (!value)
      return error(node, "feature " + feature + " is neither true nor false");
    if (feature == "default")
      config.defaultFeature = *value;
    else if (feature == "selected")
      config.selectedFeatures = *value;
    else
      config.features[feature] = *value;
  }
  return llvm::Error::success();
}

llvm::Error Reader::readSplits(yaml::Node *node, Root &root) {
  auto *list = llvm::dyn_cast_or_null<yaml::SequenceNode>(node);
  if (!list)
    return error(node, "expected a list of bit ranges");
  for (yaml::Node &item : *list) {
    llvm::Expected<std::string> text = scalar(&item);
    if (!text)
      return text.takeError();
    auto [high, low] = llvm::StringRef(*text).split(':');
    unsigned h = 0, l = 0;
    if (high.trim().getAsInteger(10, h) ||
        (low.empty() ? (l = h, false) : low.trim().getAsInteger(10, l)) ||
        l > h)
      return error(&item, "invalid bit range " + *text);
    root.splits.push_back({h, l});
  }
  return llvm::Error::success();
}

llvm::Error Reader::readList(yaml::Node *node, std::vector<std::string> &out) {
  auto *list = llvm::dyn_cast_or_null<yaml::SequenceNode>(node);
  if (!list)
    return error(node, "expected a list");
  for (yaml::Node &item : *list) {
    llvm::Expected<std::string> text = scalar(&item);
    if (!text)
      return text.takeError();
    out.push_back(*text);
  }
  return llvm::Error::success();
}

/// Reads an entry of `encodings`, a selector or a mapping with the selector
/// under `encoding` and the name of its root under `name`.
llvm::Error Reader::readSelection(yaml::Node *node, Config &config) {
  Selection selection;
  if (auto *map = llvm::dyn_cast_or_null<yaml::MappingNode>(node)) {
    for (yaml::KeyValueNode &entry : *map) {
      llvm::Expected<std::string> key = scalar(entry.getKey());
      if (!key)
        return key.takeError();
      llvm::Expected<std::string> value = scalar(entry.getValue());
      if (!value)
        return value.takeError();
      if (*key == "encoding")
        selection.selector = *value;
      else if (*key == "name")
        selection.name = *value;
      else
        return error(entry.getKey(),
                     "unknown key " + *key + " in an entry of encodings");
    }
    if (selection.selector.empty())
      return error(node, "an entry of encodings needs an encoding");
  } else {
    llvm::Expected<std::string> selector = scalar(node);
    if (!selector)
      return selector.takeError();
    selection.selector = *selector;
  }
  // A configuration that two included files share contributes its
  // selections once.
  if (!llvm::any_of(config.selections, [&](const Selection &s) {
        return s.selector == selection.selector && s.name == selection.name;
      }))
    config.selections.push_back(std::move(selection));
  return llvm::Error::success();
}

llvm::Error Reader::readFunction(yaml::Node *node, Config &config) {
  auto *map = llvm::dyn_cast_or_null<yaml::MappingNode>(node);
  if (!map)
    return error(node, "expected an entry of functions as a mapping");
  Root root;
  for (yaml::KeyValueNode &entry : *map) {
    llvm::Expected<std::string> key = scalar(entry.getKey());
    if (!key)
      return key.takeError();
    if (*key == "splits") {
      if (llvm::Error e = readSplits(entry.getValue(), root))
        return e;
      continue;
    }
    if (*key == "arguments") {
      auto *arguments =
          llvm::dyn_cast_or_null<yaml::MappingNode>(entry.getValue());
      if (!arguments)
        return error(entry.getValue(), "expected arguments as a mapping");
      for (yaml::KeyValueNode &argument : *arguments) {
        llvm::Expected<std::string> path = scalar(argument.getKey());
        if (!path)
          return path.takeError();
        llvm::Expected<std::string> text = scalar(argument.getValue());
        if (!text)
          return text.takeError();
        root.arguments.push_back({*path, *text});
      }
      continue;
    }
    llvm::Expected<std::string> value = scalar(entry.getValue());
    if (!value)
      return value.takeError();
    if (*key == "name") {
      root.name = *value;
    } else if (*key == "function") {
      root.function = *value;
    } else if (*key == "encoding") {
      for (char c : *value)
        if (c != ' ' && c != '_')
          root.encoding.push_back(c);
      if (root.encoding.empty() || llvm::any_of(root.encoding, [](char c) {
            return c != '0' && c != '1' && c != 'x';
          }))
        return error(entry.getValue(),
                     "an encoding has characters among 0, 1, and x");
    } else {
      return error(entry.getKey(),
                   "unknown key " + *key + " in an entry of functions");
    }
  }
  if (root.function.empty())
    return error(node, "an entry of functions needs a function");
  if (!root.arguments.empty() && !root.encoding.empty())
    return error(node, "an entry of functions with an encoding has no "
                       "arguments");
  if (root.name.empty())
    root.name = root.function;
  if (!llvm::any_of(config.roots, [&](const Root &r) {
        return r.name == root.name && r.function == root.function &&
               r.encoding == root.encoding && r.splits == root.splits &&
               r.arguments == root.arguments;
      }))
    config.roots.push_back(std::move(root));
  return llvm::Error::success();
}

static llvm::Error parseInto(llvm::StringRef text, llvm::StringRef name,
                             Config &config, unsigned depth);

/// Reads the configurations a configuration includes, relative to its
/// directory, into `config`.
static llvm::Error readIncluded(llvm::StringRef path, llvm::StringRef from,
                                Config &config, unsigned depth) {
  llvm::SmallString<256> resolved(path);
  if (!llvm::sys::path::is_absolute(resolved)) {
    resolved = llvm::sys::path::parent_path(from);
    llvm::sys::path::append(resolved, path);
  }
  llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>> buffer =
      llvm::MemoryBuffer::getFile(resolved);
  if (!buffer)
    return llvm::createStringError(buffer.getError(),
                                   from + ": cannot read " + resolved);
  return parseInto((*buffer)->getBuffer(), resolved, config, depth + 1);
}

llvm::Error Reader::read(yaml::MappingNode *top, Config &config) {
  // The configurations a configuration includes come before its other
  // entries, so that its own entries take precedence over theirs.
  bool first = true;
  bool included = false;
  for (yaml::KeyValueNode &entry : *top) {
    llvm::Expected<std::string> key = scalar(entry.getKey());
    if (!key)
      return key.takeError();
    yaml::Node *value = entry.getValue();
    bool isFirst = first;
    first = false;
    if (*key == "include") {
      if (included)
        return error(entry.getKey(), "include appears more than once");
      if (!isFirst)
        return error(entry.getKey(), "include comes before the other keys");
      included = true;
      if (depth >= 16)
        return error(entry.getKey(), "includes nest too deeply");
      std::vector<std::string> paths;
      if (llvm::isa<yaml::SequenceNode>(value)) {
        if (llvm::Error e = readList(value, paths))
          return e;
      } else {
        llvm::Expected<std::string> path = scalar(value);
        if (!path)
          return path.takeError();
        paths.push_back(*path);
      }
      for (const std::string &path : paths)
        if (llvm::Error e = readIncluded(path, name, config, depth))
          return e;
      continue;
    }
    if (*key == "window") {
      llvm::Expected<std::string> text = scalar(value);
      if (!text)
        return text.takeError();
      unsigned window = 0;
      if (llvm::StringRef(*text).getAsInteger(10, window) || window == 0 ||
          window % 8 != 0 || window > 1024)
        return error(value, "the window is a multiple of 8 bits up to 1024");
      config.window = window;
      config.windowDeclared = true;
    } else if (*key == "exclude-unimplemented") {
      llvm::Expected<std::string> text = scalar(value);
      if (!text)
        return text.takeError();
      std::optional<bool> b = parseBool(*text);
      if (!b)
        return error(value, "exclude-unimplemented is true or false");
      config.excludeUnimplemented = *b;
    } else if (*key == "features") {
      if (llvm::Error e = readFeatures(value, config))
        return e;
    } else if (*key == "impdef") {
      std::vector<std::pair<std::string, std::string>> pairs;
      if (llvm::Error e = readPairs(value, pairs))
        return e;
      for (auto &[k, v] : pairs)
        config.impdef[k] = v;
    } else if (*key == "pinned") {
      std::vector<std::pair<std::string, std::string>> pairs;
      if (llvm::Error e = readPairs(value, pairs))
        return e;
      for (auto &pair : pairs) {
        auto it = llvm::find_if(config.pinned, [&](const auto &p) {
          return p.first == pair.first;
        });
        if (it != config.pinned.end())
          it->second = pair.second;
        else
          config.pinned.push_back(std::move(pair));
      }
    } else if (*key == "replace") {
      std::vector<std::pair<std::string, std::string>> pairs;
      if (llvm::Error e = readPairs(value, pairs))
        return e;
      for (auto &pair : pairs) {
        auto it = llvm::find_if(config.replaced, [&](const auto &p) {
          return p.first == pair.first;
        });
        if (it != config.replaced.end())
          it->second = pair.second;
        else
          config.replaced.push_back(std::move(pair));
      }
    } else if (*key == "classes" || *key == "exclude" || *key == "cuts" ||
               *key == "state") {
      std::vector<std::string> items;
      if (llvm::Error e = readList(value, items))
        return e;
      std::vector<std::string> &out = *key == "classes"   ? config.classes
                                      : *key == "exclude" ? config.excluded
                                      : *key == "state"   ? config.state
                                                          : config.cuts;
      for (std::string &item : items)
        if (!llvm::is_contained(out, item))
          out.push_back(std::move(item));
    } else if (*key == "encodings" || *key == "functions") {
      auto *list = llvm::dyn_cast_or_null<yaml::SequenceNode>(value);
      if (!list)
        return error(value, "expected a list for " + *key);
      for (yaml::Node &item : *list)
        if (llvm::Error e = *key == "encodings" ? readSelection(&item, config)
                                                : readFunction(&item, config))
          return e;
    } else {
      return error(entry.getKey(), "unknown key " + *key);
    }
  }
  return llvm::Error::success();
}

static llvm::Error parseInto(llvm::StringRef text, llvm::StringRef name,
                             Config &config, unsigned depth) {
  llvm::SourceMgr sourceMgr;
  yaml::Stream stream(text, sourceMgr, /*ShowColors=*/false);
  Reader reader(name, depth);
  for (yaml::Document &document : stream) {
    yaml::Node *root = document.getRoot();
    if (llvm::isa_and_nonnull<yaml::NullNode>(root))
      continue;
    auto *top = llvm::dyn_cast_or_null<yaml::MappingNode>(root);
    if (!top)
      return reader.error(root, "expected a mapping at the top level");
    if (llvm::Error e = reader.read(top, config))
      return e;
  }
  if (stream.failed())
    return llvm::createStringError(llvm::inconvertibleErrorCode(),
                                   name + ": malformed YAML");
  return llvm::Error::success();
}

llvm::Expected<Config> isakit::spec::parseConfig(llvm::StringRef text,
                                                 llvm::StringRef name) {
  Config config;
  if (llvm::Error e = parseInto(text, name, config, 0))
    return std::move(e);
  auto error = [&](const llvm::Twine &message) {
    return llvm::createStringError(llvm::inconvertibleErrorCode(),
                                   name + ": " + message);
  };
  for (const auto &replacement : config.replaced) {
    const auto &from = replacement.first;
    const auto &to = replacement.second;
    if (llvm::is_contained(config.cuts, from) ||
        llvm::is_contained(config.cuts, to))
      return error("the function " +
                   (llvm::is_contained(config.cuts, from) ? from : to) +
                   " of a replacement is a cut");
    if (llvm::any_of(config.replaced,
                     [&](const auto &p) { return p.first == to; }))
      return error("the replacement " + to + " is itself replaced");
  }
  if (config.excludeUnimplemented && config.selectedFeatures)
    return error("exclude-unimplemented and the selected features exclude "
                 "each other");
  llvm::StringSet<> names;
  for (const Root &root : config.roots) {
    if (!names.insert(root.name).second)
      return error("two functions are named " + root.name);
    if (!root.encoding.empty() && root.encoding.size() != config.window)
      return error("the encoding of " + root.name + " has " +
                   llvm::Twine(root.encoding.size()) +
                   " bits, but the window has " + llvm::Twine(config.window));
    std::vector<bool> split(config.window, false);
    for (auto [high, low] : root.splits) {
      if (root.encoding.empty() || high >= config.window)
        return error("a split of " + root.name +
                     " needs an encoding bit range");
      for (unsigned bit = low; bit <= high; ++bit) {
        if (root.encoding[config.window - 1 - bit] != 'x')
          return error("a split of " + root.name +
                       " covers a fixed encoding bit");
        if (split[bit])
          return error("two splits of " + root.name + " overlap");
        split[bit] = true;
      }
    }
  }
  return config;
}

llvm::Expected<Config> isakit::spec::readConfig(llvm::StringRef path) {
  llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>> buffer =
      llvm::MemoryBuffer::getFileOrSTDIN(path);
  if (!buffer)
    return llvm::createStringError(buffer.getError(),
                                   "cannot read " + path.str());
  return parseConfig((*buffer)->getBuffer(), path);
}
