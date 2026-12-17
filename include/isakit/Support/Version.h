//===- Version.h - Version of isakit ----------------------------*- C++ -*-===//

#ifndef ISAKIT_SUPPORT_VERSION_H
#define ISAKIT_SUPPORT_VERSION_H

#include "llvm/Support/raw_ostream.h"

#include <string>

namespace isakit {

/// Returns the version of isakit followed by its revision, when the build
/// knows it.
std::string getVersion();

/// Prints the version of isakit and the versions of LLVM, CIRCT, and the Lean
/// toolchain it was built with.
void printVersion(llvm::raw_ostream &os);

} // namespace isakit

#endif // ISAKIT_SUPPORT_VERSION_H
