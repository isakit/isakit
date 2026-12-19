//===- X86Length.cpp - Lengths of x86-64 instructions ---------------------===//
//
// The length of an instruction follows from its prefixes, its opcode map and
// opcode, which tell whether a ModRM byte and an immediate follow, and the
// ModRM and SIB bytes, which tell the size of the displacement. In 64-bit
// mode, the address-size prefix keeps the form of ModRM and SIB, and a near
// branch has a 32-bit displacement whatever the operand size.
//
//===----------------------------------------------------------------------===//

#include "X86Length.h"

#include <algorithm>

using namespace llvm;

static bool inRange(uint8_t op, uint8_t first, uint8_t last) {
  return op >= first && op <= last;
}

/// Returns whether a byte is a legacy prefix other than 66 and 67.
static bool isLegacyPrefix(uint8_t b) {
  switch (b) {
  case 0xf0:
  case 0xf2:
  case 0xf3:
  case 0x26:
  case 0x2e:
  case 0x36:
  case 0x3e:
  case 0x64:
  case 0x65:
    return true;
  default:
    return false;
  }
}

/// Returns whether an opcode of the one-byte map takes a ModRM byte.
static bool map0HasModRM(uint8_t op) {
  if (op < 0x40)
    return (op & 7) < 4;
  if (inRange(op, 0x80, 0x8f) || inRange(op, 0xd0, 0xd3) ||
      inRange(op, 0xd8, 0xdf) || inRange(op, 0xc4, 0xc7))
    return true;
  switch (op) {
  case 0x62:
  case 0x63:
  case 0x69:
  case 0x6b:
  case 0xc0:
  case 0xc1:
  case 0xf6:
  case 0xf7:
  case 0xfe:
  case 0xff:
    return true;
  default:
    return false;
  }
}

/// Returns the size of the immediate of an opcode of the one-byte map, given
/// the size `z` of an immediate of the operand size, REX.W, the address-size
/// prefix, and the reg field of ModRM.
static unsigned map0Immediate(uint8_t op, unsigned z, bool w, bool address32,
                              unsigned reg) {
  if (op < 0x40)
    return (op & 7) == 4 ? 1 : (op & 7) == 5 ? z : 0;
  if (inRange(op, 0x70, 0x7f) || inRange(op, 0xb0, 0xb7) ||
      inRange(op, 0xe0, 0xe7))
    return 1;
  if (inRange(op, 0xb8, 0xbf))
    return w ? 8 : z;
  if (inRange(op, 0xa0, 0xa3))
    return address32 ? 4 : 8;
  switch (op) {
  case 0x6a:
  case 0x6b:
  case 0x80:
  case 0x83:
  case 0xa8:
  case 0xc0:
  case 0xc1:
  case 0xc6:
  case 0xcd:
  case 0xeb:
    return 1;
  case 0x68:
  case 0x69:
  case 0x81:
  case 0xa9:
  case 0xc7:
    return z;
  case 0xe8:
  case 0xe9:
    return 4;
  case 0xc2:
  case 0xca:
    return 2;
  case 0xc8:
    return 3;
  case 0xf6:
    return reg < 2 ? 1 : 0;
  case 0xf7:
    return reg < 2 ? z : 0;
  default:
    return 0;
  }
}

/// Returns whether a legacy opcode of the 0F map takes a ModRM byte.
static bool map0FHasModRM(uint8_t op) {
  if (inRange(op, 0x80, 0x8f) || inRange(op, 0xc8, 0xcf) ||
      inRange(op, 0x30, 0x37))
    return false;
  switch (op) {
  case 0x05:
  case 0x06:
  case 0x07:
  case 0x08:
  case 0x09:
  case 0x0b:
  case 0x0e:
  case 0x77:
  case 0xa0:
  case 0xa1:
  case 0xa2:
  case 0xa8:
  case 0xa9:
  case 0xaa:
    return false;
  default:
    return true;
  }
}

/// Returns the size of the immediate of an opcode of the 0F map, which a
/// legacy Jcc has as its displacement.
static unsigned map0FImmediate(uint8_t op, bool vex) {
  if (inRange(op, 0x80, 0x8f))
    return vex ? 0 : 4;
  if (inRange(op, 0x70, 0x73) || inRange(op, 0xc4, 0xc6))
    return 1;
  switch (op) {
  case 0xc2:
    return 1;
  case 0xa4:
  case 0xac:
  case 0xba:
    return vex ? 0 : 1;
  default:
    return 0;
  }
}

std::optional<unsigned>
isakit::x86InstructionLength(ArrayRef<uint8_t> bytes) {
  // The bytes past the end read as zero, which no read of a field of the
  // longest instruction passes beyond.
  uint8_t b[48] = {};
  unsigned available = std::min<size_t>(bytes.size(), 15);
  std::copy_n(bytes.begin(), available, b);
  bool operand16 = false, address32 = false, w = false;
  unsigned i = 0;
  // A REX prefix counts only before the opcode, so a legacy prefix after it
  // clears REX.W.
  for (;; ++i) {
    if (i >= 15)
      return std::nullopt;
    uint8_t p = b[i];
    if ((p & 0xf0) == 0x40) {
      w = p & 8;
      continue;
    }
    if (p == 0x66)
      operand16 = true;
    else if (p == 0x67)
      address32 = true;
    else if (!isLegacyPrefix(p))
      break;
    w = false;
  }
  unsigned map = 0;
  bool vex = false;
  switch (b[i]) {
  case 0xd5:
    map = b[i + 1] >> 7;
    w = b[i + 1] & 8;
    i += 2;
    break;
  case 0xc5:
    map = 1;
    vex = true;
    i += 2;
    break;
  case 0xc4:
    map = b[i + 1] & 0x1f;
    vex = true;
    i += 3;
    break;
  case 0x62:
    map = b[i + 1] & 7;
    vex = true;
    i += 4;
    break;
  case 0x0f:
    map = b[i + 1] == 0x38 ? 2 : b[i + 1] == 0x3a ? 3 : 1;
    i += map == 1 ? 1 : 2;
    break;
  default:
    break;
  }
  if (i >= 15)
    return std::nullopt;
  uint8_t op = b[i++];
  bool modrm;
  switch (map) {
  case 0:
    modrm = map0HasModRM(op);
    break;
  case 1:
    // VZEROUPPER and VZEROALL take no ModRM byte.
    modrm = vex ? op != 0x77 : map0FHasModRM(op);
    break;
  case 2:
  case 3:
    modrm = true;
    break;
  default:
    return std::nullopt;
  }
  unsigned reg = 0;
  if (modrm) {
    uint8_t m = b[i++];
    unsigned mod = m >> 6, rm = m & 7;
    // MOV to and from a control or debug register takes the register form
    // whatever its mod field.
    if (map == 1 && !vex && op >= 0x20 && op <= 0x23)
      mod = 3;
    reg = (m >> 3) & 7;
    if (mod != 3) {
      if (rm == 4) {
        uint8_t sib = b[i++];
        if (mod == 0 && (sib & 7) == 5)
          i += 4;
      } else if (mod == 0 && rm == 5) {
        i += 4;
      }
      i += mod == 1 ? 1 : mod == 2 ? 4 : 0;
    }
  }
  unsigned z = operand16 && !w ? 2 : 4;
  if (map == 0)
    i += map0Immediate(op, z, w, address32, reg);
  else if (map == 1)
    i += map0FImmediate(op, vex);
  else if (map == 3)
    i += 1;
  if (i > available)
    return std::nullopt;
  return i;
}
