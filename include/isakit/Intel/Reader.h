//===- Reader.h - Reader for serialized ISA ASTs ----------------*- C++ -*-===//
//
// Reads the MessagePack serialization of a typed ISA AST written by
// iii-serialize.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_INTEL_READER_H
#define ISAKIT_INTEL_READER_H

#include "isakit/Intel/AST.h"
#include "llvm/Support/Error.h"

namespace isakit::intel {

/// The version of the serialization format this reader accepts.
constexpr int64_t serializationVersion = 1;

/// The first element of the header of a serialization.
constexpr llvm::StringLiteral serializationMagic = "iii-ast";

/// Reads a program from serialized input.
llvm::Expected<std::unique_ptr<Program>>
readProgram(std::unique_ptr<llvm::MemoryBuffer> input);

/// Reads a program from a serialized file.
llvm::Expected<std::unique_ptr<Program>> readProgramFile(llvm::StringRef path);

} // namespace isakit::intel

#endif // ISAKIT_INTEL_READER_H
