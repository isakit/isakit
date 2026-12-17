//===- Version.cpp - Version of isakit ------------------------------------===//

#include "isakit/Support/Version.h"
#include "isakit/Support/Config.h"
#include "isakit/Support/VCSRevision.h"

#include "circt/Support/Version.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/VCSRevision.h"

std::string isakit::getVersion() {
  std::string version = "isakit " ISAKIT_VERSION;
#ifdef ISAKIT_REVISION
  version += " (";
  version += llvm::StringRef(ISAKIT_REVISION).take_front(12);
  version += ")";
#endif
  return version;
}

void isakit::printVersion(llvm::raw_ostream &os) {
  os << getVersion() << "\n";
#ifdef LLVM_REVISION
  os << "LLVM " << LLVM_REVISION << "\n";
#endif
  os << circt::getCirctVersion() << "\n";
  os << "Lean " << ISAKIT_LEAN_TOOLCHAIN << "\n";
}
