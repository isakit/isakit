//===- pit.c - Interval timer of the x86-64 system runtime ----------------===//
//
// An 8254 timer, whose first counter interrupts on line 0 and whose third one
// drives the speaker. The counters count in binary, and the read-back command
// latches only counts.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#define FREQUENCY 1193182
#define LINE 0

// The operating modes, in which a counter counts once or again and again.
enum { TERMINAL_COUNT = 0, RATE = 2, SQUARE_WAVE = 3 };

// The accesses to a count, as the low byte, the high byte, or both in turn.
enum { LATCH = 0, LOW = 1, HIGH = 2, BOTH = 3 };

static struct counter {
  uint8_t mode, access;
  // The first of the two bytes that a program has written.
  uint8_t low;
  bool writes_high, reads_high, is_latched, is_counting;
  uint16_t latch;
  // The count from which the counter started, and the tick at which it did.
  uint32_t reload;
  uint64_t start;
} counters[3];

// The number of interrupts that the first counter has sent since its start.
static uint64_t sent;

static bool speaker_gate;

static uint64_t ticks(void) {
  return (uint64_t)((unsigned __int128)now * FREQUENCY / TIMEBASE);
}

// The first time at which `ticks` returns at least a value.
static uint64_t time_of(uint64_t tick) {
  return (uint64_t)(((unsigned __int128)tick * TIMEBASE + FREQUENCY - 1) /
                    FREQUENCY);
}

static bool repeats(const struct counter *c) {
  return c->mode == RATE || c->mode == SQUARE_WAVE;
}

static uint16_t count_of(const struct counter *c) {
  if (!c->is_counting)
    return (uint16_t)c->reload;
  uint64_t elapsed = ticks() - c->start;
  if (c->mode == SQUARE_WAVE)
    return (uint16_t)(c->reload - elapsed * 2 % c->reload);
  if (c->mode == RATE)
    elapsed %= c->reload;
  return (uint16_t)(c->reload - elapsed);
}

static void start(struct counter *c, uint32_t count) {
  c->reload = count ? count : 0x10000;
  c->start = ticks();
  c->is_counting = c != &counters[2] || speaker_gate;
  if (c == counters)
    sent = 0;
}

bool pit_speaker(void) {
  const struct counter *c = &counters[2];
  if (!c->is_counting)
    return c->mode != TERMINAL_COUNT;
  uint64_t elapsed = ticks() - c->start;
  if (c->mode == SQUARE_WAVE)
    return elapsed % c->reload < (c->reload + 1) / 2;
  if (c->mode == RATE)
    return elapsed % c->reload != c->reload - 1;
  return elapsed >= c->reload;
}

void pit_set_gate(bool gate) {
  if (gate && !speaker_gate) {
    counters[2].start = ticks();
    counters[2].is_counting = counters[2].reload != 0;
  }
  speaker_gate = gate;
}

uint64_t pit_advance(void) {
  const struct counter *c = counters;
  if (!c->is_counting || (sent && !repeats(c)))
    return UINT64_MAX;
  uint64_t due = (ticks() - c->start) / c->reload;
  if (due > sent) {
    sent = due;
    pic_set_line(LINE, false);
    pic_set_line(LINE, true);
    if (!repeats(c))
      return UINT64_MAX;
  }
  return time_of(c->start + (sent + 1) * c->reload);
}

uint8_t pit_read(uint16_t port) {
  unsigned index = port & 3;
  if (index == 3)
    return 0xff;
  struct counter *c = &counters[index];
  uint16_t count = c->is_latched ? c->latch : count_of(c);
  bool high = c->access == HIGH || (c->access == BOTH && c->reads_high);
  if (c->access == BOTH)
    c->reads_high = !c->reads_high;
  if (c->access != BOTH || high)
    c->is_latched = false;
  return (uint8_t)(high ? count >> 8 : count);
}

static void latch(struct counter *c) {
  if (c->is_latched)
    return;
  c->latch = count_of(c);
  c->is_latched = true;
}

static void write_control(uint8_t value) {
  unsigned index = value >> 6, access = value >> 4 & 3;
  if (index == 3) {
    for (unsigned i = 0; i < 3; ++i)
      if ((value >> (i + 1) & 1) && !(value & 0x20))
        latch(&counters[i]);
    return;
  }
  struct counter *c = &counters[index];
  if (access == LATCH) {
    latch(c);
    return;
  }
  uint8_t mode = value >> 1 & 7;
  *c = (struct counter){.mode = mode > 5 ? mode - 4 : mode, .access = access};
}

void pit_write(uint16_t port, uint8_t value) {
  unsigned index = port & 3;
  if (index == 3) {
    write_control(value);
    return;
  }
  struct counter *c = &counters[index];
  if (c->access == LOW) {
    start(c, value);
  } else if (c->access == HIGH) {
    start(c, (uint32_t)value << 8);
  } else if (!c->writes_high) {
    c->low = value;
    c->writes_high = true;
  } else {
    c->writes_high = false;
    start(c, (uint32_t)value << 8 | c->low);
  }
}
