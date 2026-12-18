//===- aarch64.h - AArch64 part of the user-mode runtime --------*- C -*-===//
//
// Declarations shared by the AArch64 parts of the user-mode runtime, which
// run a statically linked AArch64 Linux program.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_AARCH64_H
#define ISAKIT_AARCH64_H

#include "../common/user.h"

// The exception that the last root took through the AArch64_TakeException
// cut.
struct guest_exception {
  unsigned type;
  uint64_t iss;
  uint64_t vaddress;
};

extern struct guest_exception last_exception;
extern int branch_taken;
extern int undefined_system;

#endif // ISAKIT_AARCH64_H
