//===- ASLDialect.cpp - ASL dialect implementation ------------------------===//
//
// This file implements the ASL dialect.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Dialect/ASL/ASLAttributes.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"

using namespace aslkit::asl;

//===----------------------------------------------------------------------===//
// Dialect specification.
//===----------------------------------------------------------------------===//

// Pull in the dialect definition.
#include "aslkit/Dialect/ASL/ASLDialect.cpp.inc"

void ASLDialect::initialize() {
  // Register types.
  registerTypes();

  // Register attributes.
  registerAttributes();

  // Register operations.
  addOperations<
#define GET_OP_LIST
#include "aslkit/Dialect/ASL/ASL.cpp.inc"
      >();
}
