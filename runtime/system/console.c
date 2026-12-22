//===- console.c - Console of the system-mode runtime ---------------------===//
//
// The standard input and output of the host, which a serial port of the
// machine reads and writes.
//
//===----------------------------------------------------------------------===//

#include "system.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

// The character that starts a command to the simulator on a terminal, Ctrl-A.
#define ESCAPE 1

static int terminal, input_ended;
static struct termios terminal_mode;

// The characters that the console has received, in a ring.
static struct {
  unsigned char data[1 << 16];
  unsigned first, count;
} received;

static void console_restore(void) {
  tcsetattr(STDIN_FILENO, TCSANOW, &terminal_mode);
}

// Restores the terminal before a signal ends the run.
static void on_signal(int number) {
  console_restore();
  raise(number);
}

void console_init(void) {
  // A process in the background may not change the mode of its terminal.
  if (!isatty(STDIN_FILENO) || tcgetpgrp(STDIN_FILENO) != getpgrp() ||
      tcgetattr(STDIN_FILENO, &terminal_mode) != 0)
    return;
  terminal = 1;
  atexit(console_restore);
  struct sigaction action = {.sa_handler = on_signal,
                             .sa_flags = (int)SA_RESETHAND};
  static const int signals[] = {SIGHUP, SIGINT, SIGQUIT, SIGTERM};
  for (unsigned i = 0; i < sizeof signals / sizeof *signals; ++i)
    sigaction(signals[i], &action, NULL);
  struct termios raw = terminal_mode;
  raw.c_iflag &= ~(tcflag_t)(ICRNL | IXON);
  raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG | IEXTEN);
  tcsetattr(STDIN_FILENO, TCSANOW, &raw);
}

// Waits for input for at most a number of nanoseconds, and returns whether
// there is some.
static int input_ready(int64_t nanoseconds) {
  struct timespec limit = {.tv_sec = nanoseconds / 1000000000,
                           .tv_nsec = nanoseconds % 1000000000};
  fd_set inputs;
  FD_ZERO(&inputs);
  if (!input_ended)
    FD_SET(STDIN_FILENO, &inputs);
  return pselect(STDIN_FILENO + 1, &inputs, NULL, NULL, &limit, NULL) == 1;
}

// On a terminal, Ctrl-A x ends the run and Ctrl-A twice sends Ctrl-A, and
// characters that the ring has no space for are lost, so that a command is
// always seen.
void console_poll(void) {
  static int escaped;
  while ((terminal || received.count < sizeof received.data) &&
         input_ready(0)) {
    unsigned char c;
    if (read(STDIN_FILENO, &c, 1) != 1) {
      input_ended = 1;
      return;
    }
    if (terminal && !escaped && c == ESCAPE) {
      escaped = 1;
      continue;
    }
    if (escaped && c == 'x')
      exit(0);
    escaped = 0;
    if (received.count < sizeof received.data)
      received
          .data[(received.first + received.count++) % sizeof received.data] = c;
  }
}

int console_is_terminal(void) { return terminal; }

unsigned console_available(void) { return received.count; }

uint8_t console_read(void) {
  uint8_t c = received.data[received.first];
  received.first = (received.first + 1) % sizeof received.data;
  --received.count;
  return c;
}

void console_write(uint8_t c) {
  putchar(c);
  fflush(stdout);
}

static int64_t now(void) {
  struct timespec time;
  clock_gettime(CLOCK_MONOTONIC, &time);
  return (int64_t)time.tv_sec * 1000000000 + time.tv_nsec;
}

// The most that the timer may be ahead of or behind the clock of the host
// before a wait takes them for equal, in nanoseconds.
#define MAX_DRIFT 100000000

uint64_t console_wait(uint64_t ticks, uint64_t time, int for_input) {
  // The difference between the clock of the host and the timer.
  static uint64_t offset;
  if (!terminal)
    return ticks;
  uint64_t tick = 1000000000 / machine.timebase, begin = (uint64_t)now();
  int64_t whole = (int64_t)(ticks * tick);
  int64_t wait = (int64_t)(time * tick + offset - begin);
  if (wait < whole - MAX_DRIFT || wait > whole + MAX_DRIFT) {
    wait = whole;
    offset = begin + (uint64_t)whole - time * tick;
  }
  int64_t end = (int64_t)begin + wait;
  for (int64_t left; (left = end - now()) > 0;) {
    if (!input_ready(left))
      continue;
    console_poll();
    if (for_input && received.count) {
      uint64_t passed = ((uint64_t)now() - begin) / tick;
      return passed < ticks ? passed : ticks;
    }
  }
  return ticks;
}
