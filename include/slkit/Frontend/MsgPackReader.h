#ifndef SLKIT_FRONTEND_MSGPACKREADER_H
#define SLKIT_FRONTEND_MSGPACKREADER_H

#include "slkit/Frontend/AST.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/MemoryBuffer.h"

namespace slkit {

/// Read a binary-serialized ASL AST (MessagePack format) from a file.
/// Returns the list of declarations, or an error.
llvm::Expected<ast::AST> readMsgPackAST(llvm::StringRef filename);

/// Read a binary-serialized ASL AST from a memory buffer.
llvm::Expected<ast::AST> readMsgPackAST(llvm::MemoryBufferRef buffer);

} // namespace slkit

#endif // SLKIT_FRONTEND_MSGPACKREADER_H
