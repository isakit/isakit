// Halts for good, or shuts the processor down with an exception that has no
// handler.
.globl start64
start64:
#ifdef SHUTDOWN
  ud2
#endif
  cli
  hlt
