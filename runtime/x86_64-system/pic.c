//===- pic.c - Interrupt controllers of the x86-64 system runtime ---------===//
//
// Two 8259 interrupt controllers, of which the second one requests its
// interrupts on line 2 of the first. A rising edge of a line requests an
// interrupt.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#define CASCADE 2

// The commands of a write to the first port.
#define ICW1 0x10
#define ICW1_NEEDS_ICW4 0x01
#define OCW3 0x08
#define OCW3_SELECT 0x02
#define OCW3_IN_SERVICE 0x01
#define OCW2_EOI 0x20
#define OCW2_SPECIFIC 0x40
#define ICW4_AUTOMATIC_EOI 0x02

static struct controller {
  uint8_t request, service, mask, lines, base;
  // The next initialization word that a write to the second port holds, or 0.
  uint8_t next_word;
  bool needs_icw4, automatic_eoi, reads_service;
} controllers[2];

bool interrupt_requested;

// Returns the line of the interrupt that a controller requests, the lowest one
// that is not masked and is lower than those in service, or -1.
static int requested_line(const struct controller *c) {
  unsigned pending = c->request & ~c->mask & 0xff;
  if (!pending)
    return -1;
  int line = __builtin_ctz(pending);
  return c->service && __builtin_ctz(c->service) <= line ? -1 : line;
}

static void set_line(struct controller *c, unsigned line, bool level) {
  uint8_t bit = (uint8_t)(1 << line);
  if (level && !(c->lines & bit))
    c->request |= bit;
  c->lines = level ? c->lines | bit : c->lines & ~bit;
}

// Follows a change of the controllers.
static void update(void) {
  bool level = requested_line(&controllers[1]) >= 0;
  set_line(&controllers[0], CASCADE, level);
  if (!level)
    controllers[0].request &= ~(1 << CASCADE);
  interrupt_requested = requested_line(&controllers[0]) >= 0;
}

void pic_set_line(unsigned line, bool level) {
  set_line(&controllers[line / 8], line % 8, level);
  update();
}

static unsigned acknowledge(struct controller *c) {
  int line = requested_line(c);
  // The interrupt of a request that has ended is that of line 7.
  if (line < 0)
    return c->base + 7;
  c->request &= ~(1 << line);
  if (!c->automatic_eoi)
    c->service |= (uint8_t)(1 << line);
  return c->base + (unsigned)line;
}

unsigned interrupt_acknowledge(void) {
  unsigned vector = acknowledge(&controllers[0]);
  if (vector == controllers[0].base + CASCADE) {
    vector = acknowledge(&controllers[1]);
    // The second controller may have another request.
    controllers[0].lines &= ~(1 << CASCADE);
  }
  update();
  return vector;
}

uint8_t pic_read(uint16_t port) {
  const struct controller *c = &controllers[port >> 7 & 1];
  if (port & 1)
    return c->mask;
  return c->reads_service ? c->service : c->request;
}

static void write_command(struct controller *c, uint8_t value) {
  if (value & ICW1) {
    *c = (struct controller){.lines = c->lines,
                             .next_word = 2,
                             .needs_icw4 = value & ICW1_NEEDS_ICW4};
  } else if (value & OCW3) {
    if (value & OCW3_SELECT)
      c->reads_service = value & OCW3_IN_SERVICE;
  } else if (value & OCW2_EOI) {
    if (value & OCW2_SPECIFIC)
      c->service &= ~(1 << (value & 7));
    else
      c->service &= c->service - 1;
  }
}

static void write_data(struct controller *c, uint8_t value) {
  switch (c->next_word) {
  case 0:
    c->mask = value;
    break;
  case 2:
    c->base = value & 0xf8;
    c->next_word = 3;
    break;
  case 3:
    c->next_word = c->needs_icw4 ? 4 : 0;
    break;
  case 4:
    c->automatic_eoi = value & ICW4_AUTOMATIC_EOI;
    c->next_word = 0;
    break;
  }
}

void pic_write(uint16_t port, uint8_t value) {
  struct controller *c = &controllers[port >> 7 & 1];
  if (port & 1)
    write_data(c, value);
  else
    write_command(c, value);
  update();
}
