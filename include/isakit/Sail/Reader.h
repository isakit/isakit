//===- Reader.h - Reader for serialized Sail ASTs ---------------*- C++ -*-===//
//
// Reads the MessagePack serialization of a typed Sail AST written by the isakit
// Sail plugin.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SAIL_READER_H
#define ISAKIT_SAIL_READER_H

#include "isakit/Sail/AST.h"
#include "llvm/Support/Error.h"

namespace isakit::sail {

/// The version of the serialization format this reader accepts.
constexpr int64_t serializationVersion = 1;

/// Reads a program from serialized input.
llvm::Expected<std::unique_ptr<Program>>
readProgram(std::unique_ptr<llvm::MemoryBuffer> input);

/// Reads a program from a serialized file.
llvm::Expected<std::unique_ptr<Program>> readProgramFile(llvm::StringRef path);

} // namespace isakit::sail

#endif // ISAKIT_SAIL_READER_H
