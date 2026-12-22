//===- decode.c - Instruction decoding of the x86-64 runtimes -------------===//
//
// Decodes instructions with the encoding tree of the model, removing the
// prefixes that have no effect, and caches the roots of instruction windows.
// The length of an instruction follows from its prefixes, its opcode, and its
// ModRM and SIB bytes.
//
//===----------------------------------------------------------------------===//

#include "decode.h"

#include <stdbool.h>
#include <string.h>

static isakit_b120 window_of(const uint8_t *bytes, unsigned size) {
  isakit_b120 window = 0;
  for (unsigned i = size; i-- > 0;)
    window = window << 8 | bytes[i];
  return window;
}

// Whether the forms of an opcode of map 0F differ by a mandatory 66, F2, or
// F3: the SSE and SSE2 opcodes, maps 0F 38 and 0F 3A, POPCNT, the groups of
// 0F 01, 0F AE, and 0F C7 /6 and /7, and WBNOINVD. The other opcodes of the
// map ignore these prefixes, as an operand size where they do not read it,
// or as the hints of HLE and BND.
static bool mandatory_prefixes(uint8_t opcode, uint8_t modrm) {
  if ((opcode >= 0x10 && opcode <= 0x17) ||
      (opcode >= 0x28 && opcode <= 0x2f) ||
      (opcode >= 0x50 && opcode <= 0x7f) ||
      (opcode >= 0xc2 && opcode <= 0xc6) || opcode >= 0xd0)
    return true;
  switch (opcode) {
  case 0x01:
  case 0x09:
  case 0x38:
  case 0x3a:
  case 0xae:
  case 0xb8:
    return true;
  case 0xc7:
    return (modrm >> 3 & 7) >= 6;
  default:
    return false;
  }
}

// Decodes an instruction whose window no root decodes as it stands. The
// encoding tree has the forms of an iform with the prefixes that change its
// decoding or its execution, in the order LOCK, F2 or F3, FS or GS, 66, 67,
// then REX. The other prefixes have no effect: the CS, DS, ES, and SS
// overrides of 64-bit mode, a REX prefix that another prefix follows, a
// prefix that a later prefix of its group replaces, and a prefix that an
// iform neither requires nor reads. The decoder orders the prefixes that
// remain and tries without the optional ones, fewest first, and among as
// many, without FS or GS, 66, 67, REX, and F2 or F3 in that order, since F2
// and F3 take precedence over 66 as mandatory prefixes. Before an opcode of
// map 0F whose forms differ by a mandatory prefix, F2 and F3 select the
// instruction, and so does 66 without them, so they are not left out, as
// REX.W is not before 0F C7, where it selects CMPXCHG16B. Before VEX, EVEX,
// and REX2 no prefix other than FS, GS, and 67 is left out. It returns the
// root, the window that it runs on, and the number of prefix bytes before that
// window.
static isakit_root_fn decode_prefixes(const uint8_t *bytes,
                                      isakit_b120 *canonical, unsigned *skip) {
  // The optional prefixes in the order in which they are left out, and
  // LOCK, which stays.
  enum { SEGMENT, OSZ, ASZ, REX, REP, LOCK, GROUPS };
  // The order of the optional prefixes in a form.
  static const unsigned order[] = {REP, SEGMENT, OSZ, ASZ, REX};
  uint8_t prefix[GROUPS] = {0};
  unsigned k = 0;
  for (; k < 14; ++k) {
    uint8_t b = bytes[k];
    if ((b & 0xf0) == 0x40) {
      prefix[REX] = b;
      continue;
    }
    if (b == 0xf0)
      prefix[LOCK] = b;
    else if (b == 0xf2 || b == 0xf3)
      prefix[REP] = b;
    else if (b == 0x64 || b == 0x65)
      prefix[SEGMENT] = b;
    else if (b == 0x66)
      prefix[OSZ] = b;
    else if (b == 0x67)
      prefix[ASZ] = b;
    else if (b != 0x2e && b != 0x36 && b != 0x3e && b != 0x26)
      break;
    prefix[REX] = 0;
  }
  unsigned fixed = 0;
  uint8_t opcode = bytes[k], next = k + 1 < 15 ? bytes[k + 1] : 0;
  uint8_t modrm = k + 2 < 15 ? bytes[k + 2] : 0;
  if (opcode == 0xc4 || opcode == 0xc5 || opcode == 0x62 || opcode == 0xd5)
    fixed = 1u << OSZ | 1u << REX | 1u << REP;
  else if (opcode == 0x0f && mandatory_prefixes(next, modrm))
    fixed = (prefix[REP] ? 0 : 1u << OSZ) | 1u << REP;
  if (opcode == 0x0f && next == 0xc7 && (prefix[REX] & 8))
    fixed |= 1u << REX;
  for (unsigned dropped = 0; dropped <= LOCK; ++dropped) {
    for (unsigned subset = 0; subset < 1u << LOCK; ++subset) {
      if ((unsigned)__builtin_popcount(subset) != dropped || (subset & fixed))
        continue;
      uint8_t out[15];
      unsigned n = 0;
      bool absent = false;
      if (prefix[LOCK])
        out[n++] = prefix[LOCK];
      for (unsigned i = 0; i < LOCK; ++i) {
        unsigned g = order[i];
        if (subset >> g & 1)
          absent |= !prefix[g];
        else if (prefix[g])
          out[n++] = prefix[g];
      }
      if (absent)
        continue;
      unsigned prefixes = n;
      for (unsigned j = k; j < 15 && n < 15; ++j)
        out[n++] = bytes[j];
      while (n < 15)
        out[n++] = 0;
      isakit_b120 window = window_of(out, 15);
      isakit_root_fn root = isakit_decode(window);
      if (root) {
        *canonical = window;
        *skip = k - prefixes;
        return root;
      }
    }
  }
  return NULL;
}

// A direct-mapped cache of the roots of instruction windows, so that an
// instruction is decoded once.
static struct decoded cache[1 << 16];

const struct decoded *decode(const uint8_t *bytes) {
  isakit_b120 window = window_of(bytes, 15);
  uint64_t low = (uint64_t)window, high = (uint64_t)(window >> 64);
  struct decoded *d = &cache[((low ^ high * UINT64_C(0x9e3779b97f4a7c15)) *
                              UINT64_C(0xff51afd7ed558ccd)) >>
                             48];
  if (__builtin_expect(d->root && d->window == window, 1))
    return d;
  d->window = d->canonical = window;
  d->skip = 0;
  d->root = isakit_decode(window);
  if (!d->root)
    d->root = decode_prefixes(bytes, &d->canonical, &d->skip);
  return d;
}

static bool in_range(uint8_t opcode, uint8_t first, uint8_t last) {
  return opcode >= first && opcode <= last;
}

// Returns whether a byte is one of a list.
static bool one_of(uint8_t opcode, const char *list, unsigned size) {
  return memchr(list, opcode, size) != NULL;
}
#define ONE_OF(opcode, list) one_of(opcode, list, sizeof list - 1)

// Returns whether an opcode of the one-byte map and of map 0F has a ModRM byte.
static bool map0_has_modrm(uint8_t opcode) {
  if (opcode < 0x40)
    return (opcode & 7) < 4;
  return in_range(opcode, 0x80, 0x8f) || in_range(opcode, 0xd0, 0xd3) ||
         in_range(opcode, 0xd8, 0xdf) ||
         ONE_OF(opcode, "\x63\x69\x6b\xc0\xc1\xc6\xc7\xf6\xf7\xfe\xff");
}

static bool map1_has_modrm(uint8_t opcode) {
  return !in_range(opcode, 0x80, 0x8f) && !in_range(opcode, 0xc8, 0xcf) &&
         !in_range(opcode, 0x30, 0x37) &&
         !ONE_OF(opcode, "\x05\x06\x07\x08\x09\x0b\x0e\x77\xa0\xa1\xa2\xa8"
                         "\xa9\xaa");
}

// Returns the size of the immediate of an opcode of the one-byte map, given the
// size of one that follows the operand size, REX.W, whether the address size is
// 32 bits, and the reg field of ModRM.
static unsigned map0_immediate(uint8_t opcode, unsigned size, bool wide,
                               bool address32, unsigned reg) {
  if (opcode < 0x40)
    return (opcode & 7) == 4 ? 1 : (opcode & 7) == 5 ? size : 0;
  if (in_range(opcode, 0xb8, 0xbf))
    return wide ? 8 : size;
  if (in_range(opcode, 0xa0, 0xa3))
    return address32 ? 4 : 8;
  if (opcode == 0xf6 || opcode == 0xf7)
    return reg >= 2 ? 0 : opcode == 0xf6 ? 1 : size;
  if (in_range(opcode, 0x70, 0x7f) || in_range(opcode, 0xb0, 0xb7) ||
      in_range(opcode, 0xe0, 0xe7) ||
      ONE_OF(opcode, "\x6a\x6b\x80\x83\xa8\xc0\xc1\xc6\xcd\xeb"))
    return 1;
  if (ONE_OF(opcode, "\x68\x69\x81\xa9\xc7"))
    return size;
  if (opcode == 0xe8 || opcode == 0xe9)
    return 4;
  if (opcode == 0xc2 || opcode == 0xca)
    return 2;
  return opcode == 0xc8 ? 3 : 0;
}

static unsigned map1_immediate(uint8_t opcode) {
  if (in_range(opcode, 0x80, 0x8f))
    return 4;
  return in_range(opcode, 0x70, 0x73) ||
         ONE_OF(opcode, "\xa4\xac\xba\xc2\xc4\xc5\xc6");
}

unsigned instruction_length(const uint8_t *bytes) {
  // The bytes past the end read as zero.
  uint8_t b[MAX_LENGTH + 8] = {0};
  memcpy(b, bytes, MAX_LENGTH);
  bool operand16 = false, address32 = false, wide = false;
  unsigned i = 0;
  // REX counts only before the opcode.
  for (;; ++i) {
    if (i == MAX_LENGTH)
      return MAX_LENGTH + 1;
    if ((b[i] & 0xf0) == 0x40) {
      wide = b[i] & 8;
      continue;
    }
    if (b[i] == 0x66)
      operand16 = true;
    else if (b[i] == 0x67)
      address32 = true;
    else if (!ONE_OF(b[i], "\xf0\xf2\xf3\x26\x2e\x36\x3e\x64\x65"))
      break;
    wide = false;
  }
  unsigned map = 0;
  if (b[i] == 0x0f) {
    ++i;
    map = b[i] == 0x38 ? 2 : b[i] == 0x3a ? 3 : 1;
    i += map > 1;
  }
  uint8_t opcode = b[i++];
  unsigned reg = 0;
  if (map > 1 || (map ? map1_has_modrm(opcode) : map0_has_modrm(opcode))) {
    uint8_t modrm = b[i++];
    unsigned mod = modrm >> 6, rm = modrm & 7;
    // A MOV of a control or debug register ignores the mod field.
    if (map == 1 && in_range(opcode, 0x20, 0x23))
      mod = 3;
    reg = modrm >> 3 & 7;
    if (mod != 3) {
      if (rm == 4)
        rm = b[i++] & 7;
      if (mod == 1)
        i += 1;
      else if (mod == 2 || rm == 5)
        i += 4;
    }
  }
  if (map == 0)
    i += map0_immediate(opcode, operand16 && !wide ? 2 : 4, wide, address32,
                        reg);
  else if (map == 1)
    i += map1_immediate(opcode);
  else if (map == 3)
    i += 1;
  return i;
}
