//===- loader.c - Program loader of the system-mode runtime ---------------===//
//
// The RAM of the machine, and the files that a run starts with: raw images,
// ELF executables, and Linux images with the header that arm64 defines.
//
//===----------------------------------------------------------------------===//

#include "system.h"

#include <elf.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static uint8_t *ram;
static uint64_t ram_size;

// The host addresses of the other memories.
#define MAX_MEMORIES 4
static uint8_t *memories[MAX_MEMORIES];

static uint8_t *allocate(uint64_t size) {
  void *base = mmap(NULL, size, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (base == MAP_FAILED)
    fatal("cannot allocate %llu bytes of RAM", (unsigned long long)size);
  return base;
}

void ram_init(uint64_t size) {
  ram = allocate(size);
  ram_size = size;
  const struct memory *m = machine.memories;
  for (unsigned i = 0; m && m[i].size; ++i)
    memories[i] = allocate(m[i].size);
}

void *ram_pointer(uint64_t address, uint64_t size) {
  uint64_t offset = address - machine.ram_base;
  if (__builtin_expect(offset < ram_size, 1))
    return size <= ram_size - offset ? ram + offset : NULL;
  const struct memory *m = machine.memories;
  for (unsigned i = 0; m && m[i].size; ++i) {
    offset = address - m[i].base;
    if (offset < m[i].size)
      return size <= m[i].size - offset ? memories[i] + offset : NULL;
  }
  return NULL;
}

// The ELF structures of the width of the guest.
#if ISAKIT_STATE_PC == 32
#define ELF(type) Elf32_##type
#define ELF_CLASS ELFCLASS32
#else
#define ELF(type) Elf64_##type
#define ELF_CLASS ELFCLASS64
#endif

// Whether an offset in a file is that of an aligned structure.
static int aligned(uint64_t offset) { return offset % sizeof(ELF(Addr)) == 0; }

// Returns the address of the symbol tohost, or 0 when the file has none.
static uint64_t find_tohost(const uint8_t *file, uint64_t size) {
  const ELF(Ehdr) *eh = (const ELF(Ehdr) *)file;
  if (eh->e_shoff > size || !aligned(eh->e_shoff) ||
      (uint64_t)eh->e_shnum * sizeof(ELF(Shdr)) > size - eh->e_shoff)
    return 0;
  const ELF(Shdr) *sh = (const ELF(Shdr) *)(file + eh->e_shoff);
  for (unsigned i = 0; i < eh->e_shnum; ++i) {
    if (sh[i].sh_type != SHT_SYMTAB || sh[i].sh_link >= eh->e_shnum)
      continue;
    const ELF(Shdr) *str = &sh[sh[i].sh_link];
    if (sh[i].sh_offset > size || !aligned(sh[i].sh_offset) ||
        sh[i].sh_size > size - sh[i].sh_offset || str->sh_offset > size ||
        str->sh_size > size - str->sh_offset)
      continue;
    const ELF(Sym) *symbols = (const ELF(Sym) *)(file + sh[i].sh_offset);
    const char *names = (const char *)file + str->sh_offset;
    static const char name[] = "tohost";
    for (uint64_t k = 0; k < sh[i].sh_size / sizeof *symbols; ++k)
      if (symbols[k].st_name < str->sh_size &&
          str->sh_size - symbols[k].st_name >= sizeof name &&
          !memcmp(names + symbols[k].st_name, name, sizeof name))
        return symbols[k].st_value;
  }
  return 0;
}

// Returns the physical address of a virtual address in a segment of an
// executable, or the address itself when no segment holds it.
static uint64_t physical_address(const ELF(Phdr) * ph, unsigned count,
                                 uint64_t address) {
  for (unsigned i = 0; i < count; ++i)
    if (ph[i].p_type == PT_LOAD && address - ph[i].p_vaddr < ph[i].p_memsz)
      return address - ph[i].p_vaddr + ph[i].p_paddr;
  return address;
}

// Returns the contents of a file, which may be a pipe, and sets its size.
static uint8_t *read_file(const char *path, uint64_t *size) {
  int fd = open(path, O_RDONLY);
  if (fd < 0)
    fatal("cannot open %s", path);
  uint64_t space = UINT64_C(1) << 20;
  uint8_t *file = malloc(space);
  ssize_t n = 0;
  *size = 0;
  while (file && (n = read(fd, file + *size, space - *size)) > 0) {
    *size += (uint64_t)n;
    if (*size == space)
      file = realloc(file, space *= 2);
  }
  if (!file || n < 0)
    fatal("cannot read %s", path);
  close(fd);
  return file;
}

// The ranges of the RAM that are in use.
static struct range {
  const char *name;
  uint64_t address, size;
} *loaded;
static size_t loaded_count;

void *ram_claim(const char *what, uint64_t address, uint64_t size) {
  void *to = ram_pointer(address, size);
  if (!to)
    fatal("%s does not fit in the RAM at 0x%llx", what,
          (unsigned long long)address);
  for (size_t i = 0; i < loaded_count; ++i)
    if (loaded[i].name != what &&
        address < loaded[i].address + loaded[i].size &&
        loaded[i].address < address + size)
      fatal("%s at 0x%llx overlaps %s at 0x%llx", what,
            (unsigned long long)address, loaded[i].name,
            (unsigned long long)loaded[i].address);
  loaded = realloc(loaded, (loaded_count + 1) * sizeof *loaded);
  if (!loaded)
    fatal("cannot load %s", what);
  loaded[loaded_count++] = (struct range){what, address, size};
  return to;
}

void load_image(const char *path, uint64_t address) {
  uint64_t size;
  uint8_t *file = read_file(path, &size);
  memcpy(ram_claim(path, address, size), file, size);
  free(file);
}

// Loads the segments of an executable at their physical addresses and
// returns the physical address of its entry point.
static struct program load_elf(const char *path, uint8_t *file, uint64_t size) {
  ELF(Ehdr) *eh = (ELF(Ehdr) *)file;
  if (size < sizeof *eh || memcmp(eh->e_ident, ELFMAG, SELFMAG) ||
      eh->e_ident[EI_CLASS] != ELF_CLASS ||
      eh->e_machine != machine.elf_machine ||
      (eh->e_type != ET_EXEC && eh->e_type != ET_DYN))
    fatal("%s is not an %s ELF executable", path, machine.architecture);
  if (eh->e_phoff > size || !aligned(eh->e_phoff) ||
      (uint64_t)eh->e_phnum * sizeof(ELF(Phdr)) > size - eh->e_phoff)
    fatal("%s has malformed program headers", path);
  ELF(Phdr) *ph = (ELF(Phdr) *)(file + eh->e_phoff);
  uint64_t lowest = UINT64_MAX;
  for (unsigned i = 0; i < eh->e_phnum; ++i)
    if (ph[i].p_type == PT_LOAD && ph[i].p_paddr < lowest)
      lowest = ph[i].p_paddr;
  // A position-independent executable that is linked at 0, or below the RAM
  // outside of every memory, is loaded relative to the start of the RAM and
  // relocates itself.
  int moves = eh->e_type == ET_DYN && lowest < machine.ram_base &&
              (!lowest || !ram_pointer(lowest, 1));
  uint64_t bias = moves ? machine.ram_base : 0;
  for (unsigned i = 0; i < eh->e_phnum; ++i) {
    if (ph[i].p_type != PT_LOAD || !ph[i].p_memsz)
      continue;
    if (ph[i].p_filesz > ph[i].p_memsz ||
        (ph[i].p_filesz &&
         (ph[i].p_offset > size || ph[i].p_filesz > size - ph[i].p_offset)))
      fatal("%s has a malformed segment", path);
    memcpy(ram_claim(path, bias + ph[i].p_paddr, ph[i].p_memsz),
           file + ph[i].p_offset, ph[i].p_filesz);
  }
  uint64_t tohost = machine.has_tohost ? find_tohost(file, size) : 0;
  if (tohost) {
    tohost = bias + physical_address(ph, eh->e_phnum, tohost);
    if (tohost % 8 || !ram_pointer(tohost, 8))
      fatal("%s has the symbol tohost at 0x%llx, which is not a word of RAM",
            path, (unsigned long long)tohost);
  }
  return (struct program){
      .entry = bias + physical_address(ph, eh->e_phnum, eh->e_entry),
      .tohost = tohost};
}

// Loads a Linux image, whose header gives its offset from the start of the RAM
// and the memory that it needs.
static struct program load_linux(const char *path, const uint8_t *file,
                                 uint64_t size) {
  uint64_t offset, memory;
  memcpy(&offset, file + 8, 8);
  memcpy(&memory, file + 16, 8);
  if (memory < size)
    memory = size;
  uint64_t entry = machine.ram_base + offset;
  memcpy(ram_claim(path, entry, memory), file, size);
  return (struct program){.entry = entry};
}

struct program load_program(const char *path) {
  uint64_t size;
  uint8_t *file = read_file(path, &size);
  uint32_t magic = 0;
  if (size >= 64)
    memcpy(&magic, file + 56, 4);
  struct program program = machine.image_magic && magic == machine.image_magic
                               ? load_linux(path, file, size)
                               : load_elf(path, file, size);
  free(file);
  return program;
}
