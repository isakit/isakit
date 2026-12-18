//===- Config.cpp - Configuration of a specialization ---------------------===//

#include "isakit/Specialize/Config.h"

#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/YAMLParser.h"

using namespace isakit::spec;
namespace yaml = llvm::yaml;

namespace {

class Reader {
public:
  explicit Reader(llvm::StringRef name) : name(name) {}

  llvm::Error error(yaml::Node *node, const llvm::Twine &message);
  llvm::Expected<std::string> scalar(yaml::Node *node);
  llvm::Error read(yaml::MappingNode *top, Config &config);

private:
  llvm::StringRef name;
  llvm::SmallString<64> storage;

  llvm::Error readFeatures(yaml::Node *node, Config &config);
  llvm::Error readPairs(yaml::Node *node,
                        std::vector<std::pair<std::string, std::string>> &out);
  llvm::Error readRoot(yaml::Node *node, Config &config);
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

llvm::Error Reader::readRoot(yaml::Node *node, Config &config) {
  auto *map = llvm::dyn_cast_or_null<yaml::MappingNode>(node);
  if (!map)
    return error(node, "expected a root as a mapping");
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
      if (root.encoding.size() != 32 || llvm::any_of(root.encoding, [](char c) {
            return c != '0' && c != '1' && c != 'x';
          }))
        return error(entry.getValue(),
                     "an encoding has 32 characters among 0, 1, and x");
    } else {
      return error(entry.getKey(), "unknown key " + *key + " in a root");
    }
  }
  if (root.function.empty() && root.encoding.empty())
    return error(node, "a root needs a function or an encoding");
  if (root.name.empty())
    root.name = root.function;
  for (auto [high, low] : root.splits) {
    if (root.encoding.empty() || high > 31)
      return error(node, "a split needs an encoding bit range");
    for (unsigned bit = low; bit <= high; ++bit)
      if (root.encoding[31 - bit] != 'x')
        return error(node, "a split covers a fixed encoding bit");
  }
  config.roots.push_back(std::move(root));
  return llvm::Error::success();
}

llvm::Error Reader::read(yaml::MappingNode *top, Config &config) {
  for (yaml::KeyValueNode &entry : *top) {
    llvm::Expected<std::string> key = scalar(entry.getKey());
    if (!key)
      return key.takeError();
    yaml::Node *value = entry.getValue();
    if (*key == "features") {
      if (llvm::Error e = readFeatures(value, config))
        return e;
    } else if (*key == "impdef") {
      std::vector<std::pair<std::string, std::string>> pairs;
      if (llvm::Error e = readPairs(value, pairs))
        return e;
      for (auto &[k, v] : pairs)
        config.impdef[k] = v;
    } else if (*key == "pinned") {
      if (llvm::Error e = readPairs(value, config.pinned))
        return e;
    } else if (*key == "classes" || *key == "exclude") {
      auto *list = llvm::dyn_cast_or_null<yaml::SequenceNode>(value);
      if (!list)
        return error(value, "expected a list for " + *key);
      for (yaml::Node &item : *list) {
        llvm::Expected<std::string> name = scalar(&item);
        if (!name)
          return name.takeError();
        (*key == "classes" ? config.classes : config.excludedEncodings)
            .push_back(*name);
      }
    } else if (*key == "cuts" || *key == "roots") {
      auto *list = llvm::dyn_cast_or_null<yaml::SequenceNode>(value);
      if (!list)
        return error(value, "expected a list for " + *key);
      for (yaml::Node &item : *list) {
        if (*key == "roots") {
          if (llvm::Error e = readRoot(&item, config))
            return e;
          continue;
        }
        llvm::Expected<std::string> cut = scalar(&item);
        if (!cut)
          return cut.takeError();
        config.cuts.push_back(*cut);
      }
    } else {
      return error(entry.getKey(), "unknown key " + *key);
    }
  }
  return llvm::Error::success();
}

llvm::Expected<Config> isakit::spec::parseConfig(llvm::StringRef text,
                                                 llvm::StringRef name) {
  llvm::SourceMgr sourceMgr;
  std::string diagnostics;
  llvm::raw_string_ostream os(diagnostics);
  yaml::Stream stream(text, sourceMgr, /*ShowColors=*/false);
  Config config;
  Reader reader(name);
  for (yaml::Document &document : stream) {
    yaml::Node *root = document.getRoot();
    if (llvm::isa_and_nonnull<yaml::NullNode>(root))
      continue;
    auto *top = llvm::dyn_cast_or_null<yaml::MappingNode>(root);
    if (!top)
      return reader.error(root, "expected a mapping at the top level");
    if (llvm::Error e = reader.read(top, config))
      return std::move(e);
  }
  if (stream.failed())
    return llvm::createStringError(llvm::inconvertibleErrorCode(),
                                   name + ": malformed YAML");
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
