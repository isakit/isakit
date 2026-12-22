//===- main.c - System mode of the C runtime ------------------------------===//
//
// Loads a program into RAM, along with raw images and a device tree for an
// operating system, and runs it from its entry point, one instruction at a
// time. The model executes each instruction, takes exceptions and interrupts,
// and translates addresses, and the runtime fetches and decodes instructions,
// advances the timer, and ends the waits for interrupts. The only source of
// time is the count of steps, so a run depends only on the program and on the
// steps at which its input arrives.
//
//===----------------------------------------------------------------------===//

#include "system.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_RAM_MIB 256

// The space for the device tree at the end of the RAM.
#define DEVICE_TREE_SIZE (UINT64_C(2) << 20)

uint64_t steps;
int trace_traps;
static int started;

_Noreturn void fatal(const char *format, ...) {
  fflush(stdout);
  va_list args;
  va_start(args, format);
  fprintf(stderr, "isakit-system: ");
  vfprintf(stderr, format, args);
  va_end(args);
  if (started)
    fprintf(stderr, " at PC 0x%llx after %llu steps",
            (unsigned long long)machine_pc(), (unsigned long long)steps);
  fprintf(stderr, "\n");
  exit(127);
}

static struct timespec start;

static void report(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  double elapsed = (double)(now.tv_sec - start.tv_sec) +
                   (double)(now.tv_nsec - start.tv_nsec) * 1e-9;
  fprintf(stderr, "isakit-system: %llu steps, %.2f MIPS\n",
          (unsigned long long)steps, (double)steps / elapsed * 1e-6);
}

static _Noreturn void usage(const char *program) {
  fprintf(stderr,
          "usage: %s [options] program\n"
          "  -l ADDR:FILE  load a raw image at a physical address\n"
          "  -m MIB        size of the RAM, %d by default\n"
          "  -n STEPS      stop with an error after this many steps\n"
          "  -t            report each trap\n",
          program, DEFAULT_RAM_MIB);
  if (machine.device_tree_register)
    fprintf(stderr,
            "  -d FILE       device tree, whose address the program gets in "
            "%s\n",
            machine.device_tree_register);
  exit(2);
}

static uint64_t number(const char *program, const char *text) {
  char *end;
  uint64_t value = strtoull(text, &end, 0);
  if (*end || !value)
    usage(program);
  return value;
}

// Loads the image of an option of the form ADDR:FILE.
static void load_option(const char *program, const char *text) {
  char *end;
  uint64_t address = strtoull(text, &end, 0);
  if (end == text || *end != ':')
    usage(program);
  load_image(end + 1, address);
}

int main(int argc, char **argv) {
  uint64_t ram_mib = DEFAULT_RAM_MIB, limit = UINT64_MAX;
  const char *device_tree = NULL;
  const char **images = calloc((size_t)argc, sizeof *images);
  unsigned image_count = 0;
  int option;
  while ((option = getopt(argc, argv, "+d:l:m:n:t")) != -1) {
    if (option == 'd' && machine.device_tree_register)
      device_tree = optarg;
    else if (option == 'l')
      images[image_count++] = optarg;
    else if (option == 'm')
      ram_mib = number(argv[0], optarg);
    else if (option == 'n')
      limit = number(argv[0], optarg);
    else if (option == 't')
      trace_traps = 1;
    else
      usage(argv[0]);
  }
  if (optind + 1 != argc)
    usage(argv[0]);
  ram_init(ram_mib << 20);
  struct program program = load_program(argv[optind]);
  for (unsigned i = 0; i < image_count; ++i)
    load_option(argv[0], images[i]);
  free(images);
  if (device_tree) {
    program.device_tree = machine.ram_base + (ram_mib << 20) - DEVICE_TREE_SIZE;
    load_image(device_tree, program.device_tree);
  }
  machine_reset(&program);
  started = 1;
  console_init();

  if (getenv("ISAKIT_STATS")) {
    clock_gettime(CLOCK_MONOTONIC, &start);
    atexit(report);
  }
  machine_run(limit);
  fatal("the limit of steps was reached");
}
