//===- Assembler.h - Assembly of single instructions ------------*- C++ -*-===//
//
// Assembles instructions with the assembly parsers of LLVM, for selecting
// instructions given as text.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_TOOLS_ASSEMBLER_H
#define ISAKIT_TOOLS_ASSEMBLER_H

#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Error.h"

#include <cstdint>
#include <vector>

namespace isakit {

/// Assembles the instructions of `source` for an architecture of the sysroot,
/// which is aarch64, riscv32, riscv64, or x86_64, and returns the bytes of each
/// instruction in memory order. The assembler accepts every extension that
/// LLVM implements for AArch64 and x86-64, the extensions of RVA23U64 for RV64,
/// and those of the hart of spec/riscv/rv32 for RV32. For RISC-V it keeps each
/// instruction in the form written rather than compressing it. x86-64 assembly is in Intel syntax unless it contains a %,
/// which marks AT&T syntax. Diagnostics of the source name it `name`.
llvm::Expected<std::vector<std::vector<uint8_t>>>
assemble(llvm::StringRef arch, llvm::StringRef source, llvm::StringRef name);

} // namespace isakit

#endif // ISAKIT_TOOLS_ASSEMBLER_H
