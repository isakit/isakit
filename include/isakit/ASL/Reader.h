//===- Reader.h - Reader for serialized ASL ASTs ----------------*- C++ -*-===//
//
// Reads the MessagePack serialization of a typed ASL AST written by
// `aslref --serialize-bin`.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_ASL_READER_H
#define ISAKIT_ASL_READER_H

#include "isakit/ASL/AST.h"
#include "llvm/Support/Error.h"

namespace isakit::asl {

/// The version of the serialization format this reader accepts.
constexpr int64_t serializationVersion = 5;

/// Reads a program from serialized input.
llvm::Expected<std::unique_ptr<Program>>
readProgram(std::unique_ptr<llvm::MemoryBuffer> input);

/// Reads a program from a serialized file.
llvm::Expected<std::unique_ptr<Program>> readProgramFile(llvm::StringRef path);

} // namespace isakit::asl

#endif // ISAKIT_ASL_READER_H
