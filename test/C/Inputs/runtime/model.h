// A model with the state that user mode requires, for tests of the runtime
// without a generated model.

#ifndef ISAKIT_MODEL_H
#define ISAKIT_MODEL_H

#include <stdint.h>

typedef struct isakit_A0 {
  uint64_t e[32];
} isakit_A0;

struct isakit_state {
  uint64_t PC;
  uint64_t SP_EL0;
  isakit_A0 R;
};

#define ISAKIT_STATE_PC 1
#define ISAKIT_STATE_SP_EL0 1
#define ISAKIT_STATE_R 1

#endif // ISAKIT_MODEL_H
