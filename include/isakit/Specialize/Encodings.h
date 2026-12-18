//===- Encodings.h - Encoding trees -----------------------------*- C++ -*-===//
//
// An encoding tree describes how an instruction set decodes an instruction
// into encodings and names the function that executes each encoding. A
// configuration selects instructions from it by encoding, as described in
// docs/Encodings.md.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SPECIALIZE_ENCODINGS_H
#define ISAKIT_SPECIALIZE_ENCODINGS_H

#include "isakit/Specialize/Config.h"

#include "llvm/Support/Error.h"

#include <optional>
#include <string>
#include <vector>

namespace isakit::spec {

/// The words that match a pattern of 32 characters among 0, 1, and x, most
/// significant bit first, and match none of the excluded patterns.
struct Condition {
  std::string pattern;
  std::vector<std::string> exclude;
};

/// Returns the conjunction of two conditions, or nothing when no word
/// satisfies it because the patterns disagree or the exclusions cover the
/// pattern.
std::optional<Condition> conjoin(const Condition &a, const Condition &b);

/// An allocated encoding of a tree.
struct TreeEncoding {
  /// The name of the encoding in the specification.
  std::string name;
  /// The name of its root, which numbers the occurrences of a name that the
  /// tree has more than once.
  std::string rootName;
  std::string function;
  std::string instructionClass;
  Condition condition;
};

struct EncodingTree {
  /// The allocated encodings in the order of the tree.
  std::vector<TreeEncoding> encodings;
};

llvm::Expected<EncodingTree> readEncodings(llvm::StringRef path);
llvm::Expected<EncodingTree> parseEncodings(llvm::StringRef text,
                                            llvm::StringRef name = "<tree>");

/// Returns whether a configuration needs an encoding tree, for a root without
/// a function or for selecting encodings by class or name.
bool needsEncodings(const Config &config);

/// Replaces each root without a function with one root for each allocated
/// encoding of the tree whose condition its pattern intersects and whose
/// class and name the configuration selects. The features of an encoding do
/// not matter, since its decode checks them.
llvm::Error expandRoots(Config &config, const EncodingTree &tree);

/// Expands the roots of a configuration with the tree at a path, which may
/// be empty when no root needs a tree.
llvm::Error expandRoots(Config &config, llvm::StringRef treePath);

} // namespace isakit::spec

#endif // ISAKIT_SPECIALIZE_ENCODINGS_H
