//===- X86Length.h - Lengths of x86-64 instructions -------------*- C++ -*-===//
//
// Finds the length of an x86-64 instruction in 64-bit mode, for splitting the
// bytes of a function into instructions.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_TOOLS_X86LENGTH_H
#define ISAKIT_TOOLS_X86LENGTH_H

#include "llvm/ADT/ArrayRef.h"

#include <cstdint>
#include <optional>

namespace isakit {

/// Returns the length in bytes of the x86-64 instruction at the start of
/// `bytes` in 64-bit mode, from its prefixes, opcode, ModRM and SIB bytes,
/// displacement, and immediate. Returns nothing for an instruction that the
/// bytes end before, that is longer than 15 bytes, or that is in an opcode
/// map other than those of the legacy, REX2, VEX, and EVEX encodings of
/// general-purpose, x87, and SIMD instructions.
std::optional<unsigned> x86InstructionLength(llvm::ArrayRef<uint8_t> bytes);

} // namespace isakit

#endif // ISAKIT_TOOLS_X86LENGTH_H
