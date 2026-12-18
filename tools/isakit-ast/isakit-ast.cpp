//===- isakit-ast.cpp - Inspect serialized ASTs ---------------------------===//
//
// Reads a typed ASL AST serialized by `aslref --serialize-bin`, or a typed ISA
// AST serialized by iii-serialize, and prints it. The format is told apart by
// the first element of the header.
//
//===----------------------------------------------------------------------===//

#include "isakit/ASL/Printer.h"
#include "isakit/ASL/Reader.h"
#include "isakit/Intel/Printer.h"
#include "isakit/Intel/Reader.h"

#include "llvm/BinaryFormat/MsgPackReader.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/WithColor.h"

using namespace llvm;

static cl::opt<std::string>
    inputFilename(cl::Positional, cl::desc("<input file>"), cl::init("-"));

static cl::opt<bool>
    annotate("annotate", cl::desc("Print locations, expression types, function "
                                  "qualifiers, and builtin flags of an ASL "
                                  "AST"));

/// Returns whether a buffer starts with the header of a serialized ISA AST.
static bool isISA(const MemoryBuffer &buffer) {
  msgpack::Reader reader(buffer.getMemBufferRef());
  msgpack::Object object;
  Expected<bool> header = reader.read(object);
  if (!header || !*header || object.Kind != msgpack::Type::Array) {
    consumeError(header.takeError());
    return false;
  }
  Expected<bool> magic = reader.read(object);
  if (!magic || !*magic) {
    consumeError(magic.takeError());
    return false;
  }
  return object.Kind == msgpack::Type::String &&
         object.Raw == isakit::intel::serializationMagic;
}

static int fail(Error error) {
  WithColor::error(errs(), "isakit-ast") << toString(std::move(error)) << "\n";
  return 1;
}

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  cl::ParseCommandLineOptions(argc, argv, "isakit serialized AST reader\n");

  ErrorOr<std::unique_ptr<MemoryBuffer>> buffer =
      MemoryBuffer::getFileOrSTDIN(inputFilename, false, false);
  if (std::error_code ec = buffer.getError())
    return fail(createStringError(ec, "cannot read " + inputFilename + ": " +
                                          ec.message()));

  if (isISA(**buffer)) {
    Expected<std::unique_ptr<isakit::intel::Program>> program =
        isakit::intel::readProgram(std::move(*buffer));
    if (!program)
      return fail(program.takeError());
    isakit::intel::printDump(outs(), **program);
    return 0;
  }

  Expected<std::unique_ptr<isakit::asl::Program>> program =
      isakit::asl::readProgram(std::move(*buffer));
  if (!program)
    return fail(program.takeError());
  isakit::asl::PrintOptions options;
  options.annotate = annotate;
  isakit::asl::printSerialized(outs(), **program, options);
  return 0;
}
