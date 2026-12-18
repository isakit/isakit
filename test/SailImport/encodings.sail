// RUN: %sail --memo-z3-path %t.z3 --isakit -o %t.msgpack --isakit-encodings %t.json --isakit-encodings-function execute_word --isakit-encodings-compressed-function execute_half %s 2> %t.err
// RUN: FileCheck %s < %t.json
// RUN: FileCheck %s --check-prefix=WARN < %t.err
// RUN: %sail --memo-z3-path %t.z3 --isakit -o %t.msgpack --isakit-encodings %t64.json --isakit-encodings-function execute_word --isakit-encodings-compressed-function execute_half --isakit-encodings-xlen 64 %s
// RUN: FileCheck %s --check-prefix=XLEN < %t64.json
// RUN: isakit --encodings %t.json --encodings-of itype | FileCheck %s --check-prefix=LOOKUP
// REQUIRES: sail

default Order dec

$include <prelude.sail>
$include <mapping.sail>

enum iop = { ADDI, ORI }
enum rm = { RNE, RTZ }
struct mulop = { high : bool, signed : bool }
union regidx = { Regidx : bits(5) }
union opt = { OA : unit, OB : unit }

union ast = {
  HINT : bits(5),
  ITYPE : (bits(12), regidx, regidx, iop),
  NOPI : unit,
  WIDE : bits(25),
  NARROW : bits(5),
  JUMP : bits(20),
  MUL : (bits(5), bits(5), mulop),
  FOP : (bits(5), rm),
  AMO : (bool, bool, bits(5)),
  SEL : opt,
  EK : (bits(2), bits(2)),
  EJ : (bits(3), bits(1)),
  K : (bits(2), bits(1)),
  E3 : bits(3),
  RV32ONLY : bits(5),
  RV64ONLY : bits(5),
  MIXED : bits(5),
  NOT64 : bits(5),
  CADD : bits(5),
  CILLEGAL : bits(16),
  ILLEGAL : bits(32),
}

val enabled : unit -> bool
function enabled() = true

let xlen : int = 64

mapping encdec_iop : iop <-> bits(3) = {
  ADDI <-> 0b000,
  ORI <-> 0b110,
}

mapping encdec_rm : rm <-> bits(3) = {
  RNE <-> 0b000,
  RTZ <-> 0b001,
}

mapping encdec_mulop : mulop <-> bits(3) = {
  struct { high = false, signed = true } <-> 0b000,
  struct { high = true, signed = true } <-> 0b001,
}

mapping encdec_opt : opt <-> bits(2) = {
  OA() <-> 0b00,
  OB() <-> 0b11,
}

mapping bool_bit : bool <-> bits(1) = {
  true <-> 0b1,
  false <-> 0b0,
}

// A mapping with a clause that is not an entry of constants leaves its bits
// free.
mapping encdec_reg : regidx <-> bits(5) = {
  forwards Regidx(r) => r,
  backwards r => Regidx(r),
}

// The guarded hint fixes more bits than ORI, so it keeps the words it shares
// with ORI, which excludes them. The ITYPE clause expands per operation, and
// NOPI, which the clauses before it cover, is left out. NARROW takes its words
// from the less specific guarded WIDE before it.
// CHECK: "name": "SailImport"
// CHECK: "name": "HINT", {{.*}} "condition": {"pattern": "000000000000xxxxx110000000010011", "exclude": []}, {{.*}} "features": "enabled()"
// CHECK: "iclass": "itype"
// CHECK: "name": "ADDI", "function": "execute_word", "condition": {"pattern": "xxxxxxxxxxxxxxxxx000xxxxx0010011", "exclude": []}, "title": "addi", "assembly": "addi <rd>, <rs1>, <imm>"
// CHECK: "name": "ORI", {{.*}} "condition": {"pattern": "xxxxxxxxxxxxxxxxx110xxxxx0010011", "exclude": ["000000000000xxxxx110000000010011"]}
// CHECK-NOT: "NOPI"
// CHECK: "name": "WIDE", {{.*}} "condition": {"pattern": "xxxxxxxxxxxxxxxxxxxxxxxxx0110111", "exclude": ["00000000000000000000xxxxx0110111"]}
// CHECK: "name": "NARROW", {{.*}} "condition": {"pattern": "00000000000000000000xxxxx0110111", "exclude": []}
// Slices of a field leave their bits free.
// CHECK: "name": "JUMP", {{.*}} "condition": {"pattern": "xxxxxxxxxxxxxxxxxxxx000001101111", "exclude": []}
// Entries may be structures, and the mnemonic comes from a mapping of them.
// CHECK: "name": "MUL", {{.*}} "condition": {"pattern": "0000001xxxxxxxxxx000000000110011"
// CHECK: "name": "MULH", {{.*}} "condition": {"pattern": "0000001xxxxxxxxxx001000000110011"
// Encodings of one clause with the same mnemonic are told apart by the
// constants they bind.
// CHECK: "name": "FOP_RNE", {{.*}} "condition": {"pattern": "000000000000xxxxx000000001010011"
// CHECK: "name": "FOP_RTZ", {{.*}} "condition": {"pattern": "000000000000xxxxx001000001010011"
// A mapping of several arguments gives part of the mnemonic.
// CHECK: "name": "AMO_AQRL", {{.*}} "condition": {"pattern": "000001100000xxxxx010000000101111"
// CHECK: "name": "AMO",
// Entries may be constructors without arguments.
// CHECK: "name": "SEL_OA", {{.*}} "condition": {"pattern": "00000000000000000000000001011011"
// CHECK: "name": "SEL_OB", {{.*}} "condition": {"pattern": "00000000000000000011000001011011"
// E3 follows K, which keeps its words, and comes before the guarded EK and
// EJ, which fix fewer bits. EJ is left with no words, and every word of the
// four patterns stays with one encoding.
// CHECK: "name": "EK", {{.*}} "condition": {"pattern": "xx1xx000000000000000000000000000", "exclude": ["111xx000000000000000000000000000"]}
// CHECK-NOT: "name": "EJ"
// CHECK: "name": "K", {{.*}} "condition": {"pattern": "xx01x000000000000000000000000000", "exclude": []}
// CHECK: "name": "E3", {{.*}} "condition": {"pattern": "11xxx000000000000000000000000000", "exclude": ["1101x000000000000000000000000000"]}
// Without a value of xlen, the guarded clause for an XLEN of 32 keeps the
// words of the one for 64.
// CHECK: "name": "RV32ONLY", {{.*}} "condition": {"pattern": "1111111xxxxx00000000000001110111"
// CHECK-NOT: "name": "RV64ONLY"
// A compressed instruction lies in the low 16 bits of the word and runs
// through the compressed function, and the clause that matches every half
// word is left out.
// CHECK: "name": "CADD", "function": "execute_half", "condition": {"pattern": "xxxxxxxxxxxxxxxx1000xxxxx0000010", "exclude": []}
// CHECK-NOT: ILLEGAL

// With an XLEN of 64, the clause for 32 never decodes, nor does one whose
// guard negates an XLEN of 64, while one whose guard xlen does not decide
// stays.
// XLEN-NOT: "name": "RV32ONLY"
// XLEN: "name": "RV64ONLY", "function": "execute_word", "condition": {"pattern": "1111111xxxxx00000000000001110111", "exclude": []}
// XLEN: "name": "MIXED", {{.*}} "condition": {"pattern": "1111111xxxxx00000001000001110111"
// XLEN-NOT: "name": "NOT64"

// WARN: isakit: warning: the encoding NOPI is covered by other clauses
// WARN: isakit: warning: the encoding EJ is covered by other clauses
// WARN: isakit: warning: the encoding RV64ONLY is covered by other clauses

// LOOKUP: ADDI  xxxxxxxxxxxxxxxxx000xxxxx0010011  addi  addi <rd>, <rs1>, <imm>
// LOOKUP: ORI   xxxxxxxxxxxxxxxxx110xxxxx0010011  ori  ori <rd>, <rs1>, <imm>
// LOOKUP-NEXT: except 000000000000xxxxx110000000010011

mapping encdec : ast <-> bits(32) = {
  HINT(rs1) <-> 0b0000000 @ 0b00000 @ rs1 @ 0b110 @ 0b00000 @ 0b0010011 when enabled(),
  ITYPE(imm, rs1, rd, op) <-> imm @ encdec_reg(rs1) @ encdec_iop(op) @ encdec_reg(rd) @ 0b0010011,
  NOPI() <-> 0b000000000000 @ 0b00001 @ 0b110 @ 0b00000 @ 0b0010011,
  WIDE(imm) <-> imm @ 0b0110111 when enabled(),
  NARROW(rd) <-> 0x00000 @ rd @ 0b0110111,
  JUMP(imm) <-> imm[19] @ imm[9..0] @ imm[10] @ imm[18..11] @ 0b00000 @ 0b1101111,
  MUL(rs2, rs1, op) <-> 0b0000001 @ rs2 @ rs1 @ encdec_mulop(op) @ 0b00000 @ 0b0110011,
  FOP(rs1, r) <-> 0b000000000000 @ rs1 @ encdec_rm(r) @ 0b00000 @ 0b1010011,
  AMO(aq, rl, rs1) <-> 0b00000 @ bool_bit(aq) @ bool_bit(rl) @ 0b00000 @ rs1 @ 0b010 @ 0b00000 @ 0b0101111,
  SEL(o) <-> 0b000000000000 @ 0b00000 @ 0b0 @ encdec_opt(o) @ 0b00000 @ 0b1011011,
  EK(a, b) <-> a @ 0b1 @ b @ 0x000000 @ 0b000 when enabled(),
  EJ(a, b) <-> a @ 0b1 @ b @ 0x000000 @ 0b000 when enabled(),
  K(a, b) <-> a @ 0b01 @ b @ 0x000000 @ 0b000,
  E3(a) <-> 0b11 @ a @ 0x000000 @ 0b000,
  RV32ONLY(r) <-> 0b1111111 @ r @ 0b00000 @ 0b000 @ 0b00000 @ 0b1110111 when xlen == 32,
  RV64ONLY(r) <-> 0b1111111 @ r @ 0b00000 @ 0b000 @ 0b00000 @ 0b1110111 when xlen == 64,
  MIXED(r) <-> 0b1111111 @ r @ 0b00000 @ 0b001 @ 0b00000 @ 0b1110111 when xlen == 32 | enabled(),
  NOT64(r) <-> 0b1111111 @ r @ 0b00000 @ 0b010 @ 0b00000 @ 0b1110111 when not_bool(xlen == 64),
  ILLEGAL(s) <-> s,
}

mapping encdec_compressed : ast <-> bits(16) = {
  CADD(r) <-> 0b100 @ 0b0 @ r @ 0b00000 @ 0b10,
  CILLEGAL(s) <-> s,
}


mapping reg_name : bits(5) <-> string = { forwards _ => "x", backwards _ => 0b00000 }
mapping regidx_name : regidx <-> string = { forwards _ => "x", backwards _ => Regidx(0b00000) }
mapping imm_name : bits(12) <-> string = { forwards _ => "0", backwards _ => 0x000 }

mapping iop_mnemonic : iop <-> string = {
  ADDI <-> "addi",
  ORI <-> "ori",
}

mapping rm_name : rm <-> string = {
  RNE <-> "rne",
  RTZ <-> "rtz",
}

mapping mul_mnemonic : mulop <-> string = {
  struct { high = false, signed = true } <-> "mul",
  struct { high = true, signed = true } <-> "mulh",
}

mapping maybe_aqrl : (bool, bool) <-> string = {
  (true, true) <-> ".aqrl",
  (true, false) <-> ".aq",
  (false, true) <-> ".rl",
  (false, false) <-> "",
}

mapping assembly : ast <-> string = {
  ITYPE(imm, rs1, rd, op) <-> iop_mnemonic(op) ^ spc() ^ regidx_name(rd) ^ sep() ^ regidx_name(rs1) ^ sep() ^ imm_name(imm),
  MUL(rs2, rs1, op) <-> mul_mnemonic(op) ^ spc() ^ reg_name(rs1) ^ sep() ^ reg_name(rs2),
  FOP(rs1, r) <-> "fop" ^ spc() ^ reg_name(rs1) ^ sep() ^ rm_name(r),
  AMO(aq, rl, rs1) <-> "amo" ^ maybe_aqrl(aq, rl) ^ spc() ^ reg_name(rs1),
}

val execute_word : bits(32) -> unit
function execute_word(_) = ()

val execute_half : bits(32) -> unit
function execute_half(_) = ()
