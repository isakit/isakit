//===- decode.h - Instruction decoding of the x86-64 runtimes ---*- C -*-===//
//
// Finds the root that executes an instruction, and the length of an
// instruction.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_X86_64_DECODE_H
#define ISAKIT_X86_64_DECODE_H

#include "model.h"

#include <stdint.h>

// The length of the longest instruction.
#define MAX_LENGTH 15

// An instruction window with its root, or null when no root decodes it.
struct decoded {
  isakit_b120 window;
  isakit_root_fn root;
  // The window that the root runs on, and the number of prefix bytes of the
  // instruction before that window.
  isakit_b120 canonical;
  unsigned skip;
};

// Decodes the instruction at the start of MAX_LENGTH bytes. The result holds
// until the next call.
const struct decoded *decode(const uint8_t *bytes);

// Returns the length of the instruction at the start of MAX_LENGTH bytes, which
// may be more than MAX_LENGTH.
unsigned instruction_length(const uint8_t *bytes);

#endif // ISAKIT_X86_64_DECODE_H
