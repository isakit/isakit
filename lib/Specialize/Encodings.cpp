//===- Encodings.cpp - Encoding trees -------------------------------------===//
//
// Reads the encoding tree that spec/aarch64/encodings.py writes and expands the
// roots of a configuration that select instructions by encoding alone.
//
//===----------------------------------------------------------------------===//

#include "isakit/Specialize/Encodings.h"

#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/ScopeExit.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Support/GlobPattern.h"
#include "llvm/Support/JSON.h"
#include "llvm/Support/MemoryBuffer.h"

using namespace isakit::spec;
namespace json = llvm::json;

namespace {

/// Returns the pattern that fixes the bits either pattern fixes, or nothing
/// when they disagree.
std::optional<std::string> merge(llvm::StringRef a, llvm::StringRef b) {
  std::string out(a);
  for (size_t i = 0; i < out.size(); ++i) {
    if (out[i] == 'x')
      out[i] = b[i];
    else if (b[i] != 'x' && b[i] != out[i])
      return std::nullopt;
  }
  return out;
}

/// Returns whether every window that matches `specific` matches `general`.
bool contains(llvm::StringRef general, llvm::StringRef specific) {
  for (size_t i = 0; i < general.size(); ++i)
    if (general[i] != 'x' && general[i] != specific[i])
      return false;
  return true;
}

bool isPattern(llvm::StringRef pattern, unsigned window) {
  return pattern.size() == window && llvm::all_of(pattern, [](char c) {
           return c == '0' || c == '1' || c == 'x';
         });
}

/// Returns whether excluded patterns cover every window of a pattern, by
/// splitting the pattern on a bit an exclusion fixes until each exclusion
/// contains the pattern or leaves it.
bool covered(const std::string &pattern, llvm::ArrayRef<std::string> exclude) {
  std::vector<std::string> overlapping;
  for (const std::string &e : exclude) {
    if (!merge(pattern, e))
      continue;
    if (contains(e, pattern))
      return true;
    overlapping.push_back(e);
  }
  if (overlapping.empty())
    return false;
  size_t bit = 0;
  while (pattern[bit] != 'x' || overlapping.front()[bit] == 'x')
    ++bit;
  std::string zero = pattern, one = pattern;
  zero[bit] = '0';
  one[bit] = '1';
  return covered(zero, overlapping) && covered(one, overlapping);
}

class Reader {
public:
  Reader(llvm::StringRef name, unsigned window) : name(name), window(window) {}

  llvm::Error node(const json::Object &object, EncodingTree &tree,
                   std::vector<std::string> &path);

private:
  llvm::StringRef name;
  unsigned window;

  llvm::Error error(const llvm::Twine &message) {
    return llvm::createStringError(llvm::inconvertibleErrorCode(),
                                   name + ": " + message);
  }
  llvm::Expected<Condition> condition(const json::Object &object);
};

llvm::Expected<Condition> Reader::condition(const json::Object &object) {
  const json::Object *c = object.getObject("condition");
  std::optional<llvm::StringRef> pattern =
      c ? c->getString("pattern") : std::nullopt;
  const json::Array *exclude = c ? c->getArray("exclude") : nullptr;
  if (!pattern || !isPattern(*pattern, window) || !exclude)
    return error("a node or an encoding needs a condition of " +
                 llvm::Twine(window) + " bits");
  Condition result{pattern->str(), {}};
  for (const json::Value &e : *exclude) {
    std::optional<llvm::StringRef> p = e.getAsString();
    if (!p || !isPattern(*p, window))
      return error("an exclusion is a pattern of " + llvm::Twine(window) +
                   " bits");
    result.exclude.push_back(p->str());
  }
  return result;
}

llvm::Error Reader::node(const json::Object &object, EncodingTree &tree,
                         std::vector<std::string> &path) {
  std::optional<llvm::StringRef> nodeName = object.getString("name");
  if (!nodeName)
    nodeName = object.getString("iclass");
  bool named = nodeName && *nodeName != "root";
  if (named)
    path.push_back(nodeName->str());
  llvm::scope_exit popped([&] {
    if (named)
      path.pop_back();
  });
  if (const json::Array *children = object.getArray("children")) {
    for (const json::Value &child : *children) {
      const json::Object *c = child.getAsObject();
      if (!c)
        return error("a child is an object");
      if (llvm::Error e = node(*c, tree, path))
        return e;
    }
    return llvm::Error::success();
  }
  const json::Array *encodings = object.getArray("encodings");
  if (!encodings)
    return llvm::Error::success();
  for (const json::Value &value : *encodings) {
    const json::Object *e = value.getAsObject();
    if (!e)
      return error("an encoding is an object");
    if (e->getBoolean("unallocated").value_or(false))
      continue;
    std::optional<llvm::StringRef> encodingName = e->getString("name");
    std::optional<llvm::StringRef> function = e->getString("function");
    if (!encodingName || !function)
      return error("an encoding needs a name and a function");
    llvm::Expected<Condition> c = condition(*e);
    if (!c)
      return c.takeError();
    const json::Value *instructionClass = e->get("class");
    if (instructionClass && !instructionClass->getAsString())
      return error("the class of an encoding is a string");
    std::vector<std::pair<std::string, std::string>> decodeFeatures;
    if (const json::Value *list = e->get("decode_features")) {
      const json::Array *entries = list->getAsArray();
      if (!entries)
        return error("the decode features of an encoding are an array");
      for (const json::Value &entry : *entries) {
        const json::Object *o = entry.getAsObject();
        std::optional<llvm::StringRef> feature =
            o ? o->getString("feature") : std::nullopt;
        std::optional<llvm::StringRef> pattern =
            o ? o->getString("pattern") : std::nullopt;
        if (!feature || !pattern || !isPattern(*pattern, window))
          return error("a decode feature has a feature and a pattern of " +
                       llvm::Twine(window) + " bits");
        decodeFeatures.emplace_back(feature->str(), pattern->str());
      }
    }
    tree.encodings.push_back(
        {encodingName->str(), encodingName->str(), function->str(),
         e->getString("class").value_or("").str(), std::move(*c), path,
         e->getString("features").value_or("").str(), std::move(decodeFeatures),
         e->getString("title").value_or("").str(),
         e->getString("label").value_or("").str(),
         e->getString("assembly").value_or("").str()});
  }
  return llvm::Error::success();
}

} // namespace

std::optional<Condition> isakit::spec::conjoin(const Condition &a,
                                               const Condition &b) {
  std::optional<std::string> pattern = merge(a.pattern, b.pattern);
  if (!pattern)
    return std::nullopt;
  Condition result{*pattern, {}};
  for (const std::vector<std::string> *list : {&a.exclude, &b.exclude}) {
    for (const std::string &e : *list) {
      if (!merge(*pattern, e))
        continue;
      if (contains(e, *pattern))
        return std::nullopt;
      if (llvm::any_of(result.exclude,
                       [&](const std::string &x) { return contains(x, e); }))
        continue;
      llvm::erase_if(result.exclude,
                     [&](const std::string &x) { return contains(e, x); });
      result.exclude.push_back(e);
    }
  }
  if (covered(result.pattern, result.exclude))
    return std::nullopt;
  return result;
}

llvm::Expected<EncodingTree>
isakit::spec::parseEncodings(llvm::StringRef text, llvm::StringRef name) {
  llvm::Expected<json::Value> value = json::parse(text);
  if (!value)
    return llvm::createStringError(llvm::inconvertibleErrorCode(),
                                   name + ": " + toString(value.takeError()));
  const json::Object *document = value->getAsObject();
  const json::Object *root = document ? document->getObject("root") : nullptr;
  if (!root || document->getInteger("format") != 1)
    return llvm::createStringError(llvm::inconvertibleErrorCode(),
                                   name + ": not an encoding tree of format 1");
  EncodingTree tree;
  if (const json::Value *window = document->get("window")) {
    std::optional<int64_t> bits = window->getAsInteger();
    if (!bits || *bits <= 0 || *bits % 8 != 0 || *bits > 1024)
      return llvm::createStringError(
          llvm::inconvertibleErrorCode(),
          name + ": the window is a multiple of 8 bits up to 1024");
    tree.window = *bits;
  }
  std::vector<std::string> path;
  if (llvm::Error e = Reader(name, tree.window).node(*root, tree, path))
    return std::move(e);
  llvm::StringMap<unsigned> counts, seen;
  for (const TreeEncoding &e : tree.encodings)
    ++counts[e.name];
  for (TreeEncoding &e : tree.encodings)
    if (counts[e.name] > 1)
      e.rootName = e.name + "_" + std::to_string(seen[e.name]++);
  for (const TreeEncoding &e : tree.encodings)
    if (e.rootName != e.name && counts.count(e.rootName))
      return llvm::createStringError(llvm::inconvertibleErrorCode(),
                                     name + ": the numbered name " +
                                         e.rootName + " is taken");
  return tree;
}

llvm::Expected<EncodingTree> isakit::spec::readEncodings(llvm::StringRef path) {
  llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>> buffer =
      llvm::MemoryBuffer::getFile(path);
  if (!buffer)
    return llvm::createStringError(buffer.getError(),
                                   "cannot read " + path + ": " +
                                       buffer.getError().message());
  return parseEncodings((*buffer)->getBuffer(), path);
}

/// Returns the pattern a selector writes, with its spaces and underscores
/// removed, or nothing when the selector is a name. A pattern must have a
/// bit for each bit of the window.
static llvm::Expected<std::optional<std::string>>
patternOf(llvm::StringRef selector, unsigned window) {
  std::string pattern;
  for (char c : selector)
    if (c != ' ' && c != '_')
      pattern.push_back(c);
  if (pattern.empty() || !llvm::all_of(pattern, [](char c) {
        return c == '0' || c == '1' || c == 'x';
      }))
    return std::nullopt;
  if (pattern.size() != window)
    return llvm::createStringError(
        llvm::inconvertibleErrorCode(),
        "the pattern " + pattern + " does not have the " + llvm::Twine(window) +
            " bits of the window");
  return pattern;
}

/// Returns whether a name names an encoding, its encoding class, or a group
/// that holds it. A name with `*` or `?` is a glob pattern, which matches any
/// of these names that fits it.
static bool isNamed(const TreeEncoding &e, llvm::StringRef name) {
  if (name.find_first_of("*?") == llvm::StringRef::npos)
    return e.name == name || e.rootName == name ||
           llvm::is_contained(e.path, name);
  llvm::Expected<llvm::GlobPattern> glob = llvm::GlobPattern::create(name);
  if (!glob) {
    llvm::consumeError(glob.takeError());
    return false;
  }
  return glob->match(e.name) || glob->match(e.rootName) ||
         llvm::any_of(e.path,
                      [&](const std::string &p) { return glob->match(p); });
}

/// Returns the value of the expression of the features of an encoding, made of
/// feature names, `!`, `&&`, `||`, and parentheses, under the values that
/// `value` gives the names. A comparison of a field with a literal, such as
/// `CR4.OSXSAVE == 0b1`, and a field alone are terms that hold. An expression
/// that does not parse holds, and so does one that negates a term that holds
/// without a value.
static bool featuresHold(llvm::StringRef text,
                         llvm::function_ref<bool(llvm::StringRef)> value) {
  size_t pos = 0;
  bool ok = true;
  // Whether a term since the start of the innermost negation holds without a
  // value.
  bool unknown = false;
  auto skip = [&] {
    while (pos < text.size() && text[pos] == ' ')
      ++pos;
  };
  auto take = [&](llvm::StringRef token) {
    skip();
    if (!text.substr(pos).starts_with(token))
      return false;
    pos += token.size();
    return true;
  };
  std::function<bool()> disjunction;
  std::function<bool()> factor = [&]() -> bool {
    if (take("!")) {
      bool outer = unknown;
      unknown = false;
      bool v = !factor();
      if (unknown)
        ok = false;
      unknown = unknown || outer;
      return v;
    }
    if (take("(")) {
      bool v = disjunction();
      ok = ok && take(")");
      return v;
    }
    skip();
    auto word = [&] {
      size_t end = pos;
      while (end < text.size() &&
             (llvm::isAlnum(text[end]) || text[end] == '_' || text[end] == '.'))
        ++end;
      llvm::StringRef w = text.slice(pos, end);
      pos = end;
      return w;
    };
    llvm::StringRef name = word();
    if (name.empty() || llvm::isDigit(name.front())) {
      ok = false;
      return true;
    }
    if (take("==") || take("!=")) {
      skip();
      if (word().empty())
        ok = false;
      unknown = true;
      return true;
    }
    if (name.contains('.')) {
      unknown = true;
      return true;
    }
    return value(name);
  };
  auto conjunction = [&] {
    bool v = factor();
    while (take("&&"))
      v = factor() && v;
    return v;
  };
  disjunction = [&] {
    bool v = conjunction();
    while (take("||"))
      v = conjunction() || v;
    return v;
  };
  bool v = disjunction();
  skip();
  return !ok || pos != text.size() || v;
}

llvm::Expected<std::vector<const TreeEncoding *>>
isakit::spec::lookupEncodings(const EncodingTree &tree,
                              llvm::StringRef selector) {
  std::vector<const TreeEncoding *> result;
  llvm::Expected<std::optional<std::string>> pattern =
      patternOf(selector, tree.window);
  if (!pattern)
    return pattern.takeError();
  if (*pattern) {
    std::string &p = **pattern;
    for (const TreeEncoding &e : tree.encodings)
      if (conjoin({p, {}}, e.condition))
        result.push_back(&e);
    if (result.empty())
      return llvm::createStringError(llvm::inconvertibleErrorCode(),
                                     "the pattern " + p +
                                         " selects no encoding of the tree");
    return result;
  }
  for (const TreeEncoding &e : tree.encodings)
    if (isNamed(e, selector))
      result.push_back(&e);
  if (result.empty())
    return llvm::createStringError(llvm::inconvertibleErrorCode(),
                                   "the tree has no encoding, class, or "
                                   "group named " +
                                       selector);
  return result;
}

bool isakit::spec::needsEncodings(const Config &config) {
  return !config.selections.empty() || !config.classes.empty() ||
         !config.excluded.empty();
}

llvm::Error isakit::spec::expandRoots(Config &config,
                                      llvm::StringRef treePath) {
  if (!needsEncodings(config))
    return llvm::Error::success();
  if (treePath.empty())
    return llvm::createStringError(
        llvm::inconvertibleErrorCode(),
        "the configuration needs an encoding tree, given with --encodings");
  llvm::Expected<EncodingTree> tree = readEncodings(treePath);
  if (!tree)
    return tree.takeError();
  return expandRoots(config, *tree);
}

llvm::Error isakit::spec::expandRoots(Config &config,
                                      const EncodingTree &tree) {
  auto error = [](const llvm::Twine &message) {
    return llvm::createStringError(llvm::inconvertibleErrorCode(), message);
  };
  if (!config.windowDeclared) {
    config.window = tree.window;
    for (const Root &r : config.roots)
      if (!r.encoding.empty() && r.encoding.size() != tree.window)
        return error("the encoding of " + r.name + " has " +
                     llvm::Twine(r.encoding.size()) +
                     " bits, but the encoding tree has a window of " +
                     llvm::Twine(tree.window) +
                     " bits, which the configuration declares with window");
  } else if (config.window != tree.window) {
    return error("the encoding tree has a window of " +
                 llvm::Twine(tree.window) +
                 " bits, but the configuration has a window of " +
                 llvm::Twine(config.window) + " bits");
  }
  llvm::StringSet<> classes;
  for (const TreeEncoding &encoding : tree.encodings)
    classes.insert(encoding.instructionClass);
  for (const std::string &c : config.classes)
    if (!classes.contains(c))
      return error("the tree has no class " + c);
  // An excluded pattern becomes an exclusion of every condition, and an
  // excluded name leaves out the encodings it names.
  Condition outside{std::string(tree.window, 'x'), {}};
  std::vector<std::string> excludedNames;
  for (const std::string &x : config.excluded) {
    llvm::Expected<std::optional<std::string>> pattern =
        patternOf(x, tree.window);
    if (!pattern)
      return pattern.takeError();
    if (*pattern) {
      outside.exclude.push_back(**pattern);
      continue;
    }
    if (llvm::none_of(tree.encodings,
                      [&](const TreeEncoding &e) { return isNamed(e, x); }))
      return error("the tree has no encoding, class, or group named " + x);
    excludedNames.push_back(x);
  }
  // The conditions of the roots of each encoding.
  llvm::StringMap<std::vector<Condition>> selected;
  // The features that the configuration implements before the selections add
  // the features of the encodings they select.
  const llvm::StringMap<bool> implemented = config.features;
  for (const Selection &selection : config.selections) {
    llvm::Expected<std::optional<std::string>> written =
        patternOf(selection.selector, tree.window);
    if (!written)
      return written.takeError();
    std::optional<std::string> pattern = *written;
    std::vector<Root> expanded;
    for (const TreeEncoding &encoding : tree.encodings) {
      if (!pattern && !isNamed(encoding, selection.selector))
        continue;
      if (!config.classes.empty() &&
          !llvm::is_contained(config.classes, encoding.instructionClass))
        continue;
      if (llvm::any_of(excludedNames, [&](const std::string &x) {
            return isNamed(encoding, x);
          }))
        continue;
      if (config.excludeUnimplemented &&
          !featuresHold(encoding.features, [&](llvm::StringRef name) {
            auto feature = implemented.find(name);
            if (feature != implemented.end())
              return feature->second;
            for (const auto &[path, text] : config.pinned)
              if (path == name)
                return text != "false" && text != "FALSE";
            return config.defaultFeature;
          }))
        continue;
      std::optional<Condition> condition =
          conjoin({pattern.value_or(std::string(tree.window, 'x')), {}},
                  encoding.condition);
      if (condition)
        condition = conjoin(*condition, outside);
      if (!condition)
        continue;
      std::vector<Condition> &others = selected[encoding.rootName];
      for (const Condition &other : others)
        if (conjoin(other, *condition))
          return error("two selections select overlapping parts of the "
                       "encoding " +
                       encoding.rootName);
      others.push_back(*condition);
      if (config.selectedFeatures)
        for (llvm::StringRef rest = encoding.features; !rest.empty();) {
          size_t start = rest.find("FEAT_");
          if (start == llvm::StringRef::npos)
            break;
          rest = rest.drop_front(start);
          size_t end = 0;
          while (end < rest.size() &&
                 (llvm::isAlnum(rest[end]) || rest[end] == '_'))
            ++end;
          config.features.try_emplace(rest.take_front(end), true);
          rest = rest.drop_front(end);
        }
      if (config.selectedFeatures)
        for (const auto &[feature, pattern] : encoding.decodeFeatures)
          if (conjoin(*condition, {pattern, {}}))
            config.features.try_emplace(feature, true);
      Root r;
      r.name = encoding.rootName;
      r.function = encoding.function;
      r.encoding = condition->pattern;
      r.exclude = condition->exclude;
      r.encodingName = encoding.rootName;
      expanded.push_back(std::move(r));
    }
    if (expanded.empty())
      return error("the selection " + selection.selector +
                   " selects no encoding of the tree");
    if (!selection.name.empty()) {
      if (expanded.size() != 1)
        return error("the selection " + selection.selector + " selects " +
                     llvm::Twine(expanded.size()) +
                     " encodings, and a name needs one");
      expanded.front().name = selection.name;
    }
    for (Root &r : expanded)
      config.roots.push_back(std::move(r));
  }
  llvm::StringSet<> rootNames;
  for (const Root &r : config.roots)
    if (!rootNames.insert(r.name).second)
      return error("two roots are named " + r.name);
  return llvm::Error::success();
}
