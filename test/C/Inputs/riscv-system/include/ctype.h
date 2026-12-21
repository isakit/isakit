// The function of ctype.h that the v environment of riscv-tests uses.
#define isdigit(c) ((unsigned)(c) - 0x30 < 10)
#define isspace(c) ((c) == 0x20)
