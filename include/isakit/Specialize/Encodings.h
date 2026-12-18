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

/// The instruction windows that match a pattern of characters among 0, 1, and
/// x, one for each bit of the window, most significant bit first, and match
/// none of the excluded patterns.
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
  /// The names of the groups of the tree that hold the encoding, outermost
  /// first, followed by the name of its encoding class.
  std::vector<std::string> path;
  /// The expression of the features it needs, or empty.
  std::string features;
  /// The features whose absence its decode makes undefined, each with the
  /// pattern of the words for which that check applies.
  std::vector<std::pair<std::string, std::string>> decodeFeatures;
  /// The title of its instruction, its label among the encodings of the
  /// instruction, and its assembly syntax, which may be empty.
  std::string title;
  std::string label;
  std::string assembly;
};

struct EncodingTree {
  /// The width in bits of the instruction window of the patterns.
  unsigned window = 32;
  /// The allocated encodings in the order of the tree.
  std::vector<TreeEncoding> encodings;
};

llvm::Expected<EncodingTree> readEncodings(llvm::StringRef path);
llvm::Expected<EncodingTree> parseEncodings(llvm::StringRef text,
                                            llvm::StringRef name = "<tree>");

/// Returns the allocated encodings that a selector names. A pattern of the
/// window selects the encodings whose conditions it intersects, and a name
/// the encoding, the encoding class, or the group of the tree of that name.
llvm::Expected<std::vector<const TreeEncoding *>>
lookupEncodings(const EncodingTree &tree, llvm::StringRef selector);

/// Returns whether a configuration needs an encoding tree, which it does when
/// it selects encodings or restricts the selection.
bool needsEncodings(const Config &config);

/// Adds a root for each allocated encoding of the tree that a selection of
/// the configuration selects and its classes and exclusions leave in. A
/// configuration that declares no window takes the window of the tree, and
/// one that declares a window fails unless it is that of the tree. A pattern
/// selects the encodings whose conditions it intersects and a name those it
/// names. The features of an encoding do not affect the selection, since its
/// decode checks them, and with `selectedFeatures` the configuration
/// implements every feature a selected encoding names, and every feature of
/// its decode whose check applies to a selected window.
llvm::Error expandRoots(Config &config, const EncodingTree &tree);

/// Expands the roots of a configuration with the tree at a path, which may
/// be empty when no root needs a tree.
llvm::Error expandRoots(Config &config, llvm::StringRef treePath);

} // namespace isakit::spec

#endif // ISAKIT_SPECIALIZE_ENCODINGS_H
