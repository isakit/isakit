//===- Relocations.h - Relocations of object files --------------*- C++ -*-===//
//
// Describes the relocations of an object file by the values that a linker
// writes into the fields of instructions.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_TOOLS_ISAKIT_RELOCATIONS_H
#define ISAKIT_TOOLS_ISAKIT_RELOCATIONS_H

#include "isakit/Model/Model.h"

#include "llvm/Object/ELFObjectFile.h"
#include "llvm/Support/Error.h"

#include <optional>

namespace isakit {

/// Returns a relocation of the instruction of `size` bytes at `address` in its
/// section. The instruction must hold every field of the relocation.
llvm::Expected<model::Relocation>
readRelocation(const llvm::object::ELFObjectFileBase &file,
               const llvm::object::RelocationRef &relocation, uint64_t address,
               unsigned size);

} // namespace isakit

#endif // ISAKIT_TOOLS_ISAKIT_RELOCATIONS_H
