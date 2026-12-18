//===- Config.h - Configuration of a specialization -------------*- C++ -*-===//
//
// A configuration fixes the features, implementation choices, and part of the
// processor state of a specialization, names the functions left abstract,
// and lists the roots to specialize. docs/PartialEvaluation.md describes the
// format.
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
  /// The encoding pattern, most significant bit first, with spaces removed.
  /// Empty when the root takes no instruction.
  std::string encoding;
  /// The patterns the instruction does not match, from the condition of an
  /// encoding of an encoding tree.
  std::vector<std::string> exclude;
  /// The bit ranges of the encoding to split on, as pairs of the high and the
  /// low bit.
  std::vector<std::pair<unsigned, unsigned>> splits;
};

struct Config {
  bool defaultFeature = false;
  llvm::StringMap<bool> features;
  /// The values of implementation choices by their string or function name,
  /// as written in the configuration.
  llvm::StringMap<std::string> impdef;
  /// The pinned globals and fields by their path, with their values as
  /// written in the configuration.
  std::vector<std::pair<std::string, std::string>> pinned;
  std::vector<std::string> cuts;
  std::vector<Root> roots;
  /// The instruction classes of the encodings a root without a function
  /// selects from an encoding tree, or every class when empty.
  std::vector<std::string> classes;
  /// The names of encodings that roots without a function do not select.
  std::vector<std::string> excludedEncodings;
};

llvm::Expected<Config> readConfig(llvm::StringRef path);
llvm::Expected<Config> parseConfig(llvm::StringRef text,
                                   llvm::StringRef name = "<config>");

} // namespace isakit::spec

#endif // ISAKIT_SPECIALIZE_CONFIG_H
