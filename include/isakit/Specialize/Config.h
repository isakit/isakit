//===- Config.h - Configuration of a specialization -------------*- C++ -*-===//
//
// A configuration fixes the features, implementation choices, and part of the
// processor state of a specialization, names the functions left abstract,
// and selects the encodings or names the functions to specialize.
// docs/Encodings.md and docs/PartialEvaluation.md describe the format.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SPECIALIZE_CONFIG_H
#define ISAKIT_SPECIALIZE_CONFIG_H

#include "llvm/ADT/StringMap.h"
#include "llvm/Support/Error.h"

#include <string>
#include <utility>
#include <vector>

namespace isakit::spec {

struct Root {
  std::string name;
  std::string function;
  /// The encoding pattern of the instruction window, most significant bit
  /// first, with spaces removed. Empty when the root takes no instruction.
  std::string encoding;
  /// The patterns the instruction does not match, from the condition of an
  /// encoding of an encoding tree.
  std::vector<std::string> exclude;
  /// The bit ranges of the encoding to split on, as pairs of the high and the
  /// low bit.
  std::vector<std::pair<unsigned, unsigned>> splits;
  /// The root name of the encoding of an encoding tree that the root comes
  /// from, or empty for a root that names its function.
  std::string encodingName;
  /// The values that the arguments of a root without an encoding hold, by
  /// path, written as pinned values are.
  std::vector<std::pair<std::string, std::string>> arguments;
};

/// A selection of encodings of an encoding tree.
struct Selection {
  /// A pattern of the instruction window, or the name of an encoding, an
  /// encoding class, or a group of the tree.
  std::string selector;
  /// The name of the root of the one encoding the selection selects, or
  /// empty for the name of the encoding.
  std::string name;
};

struct Config {
  /// The width in bits of the instruction window, the little-endian load of
  /// the bytes at the PC that a root takes as its instruction. Every pattern
  /// of the configuration and of its encoding tree has this many bits. A
  /// configuration that does not declare it takes the window of its tree.
  unsigned window = 32;
  bool windowDeclared = false;
  bool defaultFeature = false;
  /// Whether the features that the selected encodings need are implemented,
  /// unless `features` says otherwise.
  bool selectedFeatures = false;
  llvm::StringMap<bool> features;
  /// Whether the selections leave out the encodings of a tree whose features
  /// the configuration does not implement, by `features`, by the boolean
  /// globals of the features that it pins, or by default.
  bool excludeUnimplemented = false;
  /// The values of implementation choices by their string or function name,
  /// as written in the configuration.
  llvm::StringMap<std::string> impdef;
  /// The pinned globals and fields by their path, with their values as
  /// written in the configuration.
  std::vector<std::pair<std::string, std::string>> pinned;
  std::vector<std::string> cuts;
  /// The paths of the globals that the state of every model holds, whether or
  /// not a root uses them, or empty for the globals that the roots use.
  std::vector<std::string> state;
  /// The functions whose calls call another function instead, by name, with
  /// the name of the replacement. The calls in the replacement itself call
  /// the replaced function.
  std::vector<std::pair<std::string, std::string>> replaced;
  /// The roots to specialize: the functions the configuration names, and
  /// the encodings its selections select once they are expanded.
  std::vector<Root> roots;
  std::vector<Selection> selections;
  /// The instruction classes the selections are restricted to, or every
  /// class when empty.
  std::vector<std::string> classes;
  /// The selectors of the encodings, or the patterns of the words, that the
  /// selections leave out.
  std::vector<std::string> excluded;
};

llvm::Expected<Config> readConfig(llvm::StringRef path);
llvm::Expected<Config> parseConfig(llvm::StringRef text,
                                   llvm::StringRef name = "<config>");

} // namespace isakit::spec

#endif // ISAKIT_SPECIALIZE_CONFIG_H
