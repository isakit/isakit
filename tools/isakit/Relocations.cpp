//===- Relocations.cpp - Relocations of object files ----------------------===//

#include "Relocations.h"

#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/BinaryFormat/ELF.h"

using namespace llvm;
using isakit::model::Relocation;

/// Returns the value and the fields of a relocation type of AArch64.
static std::optional<Relocation> describeAArch64(uint64_t type) {
  using Kind = Relocation::Kind;
  auto relative = [](unsigned bits, unsigned width) {
    return Relocation{
        Kind::Distance, bits, 2, {{width == 26 ? 0u : 5u, width, 2}}};
  };
  auto offset = [](unsigned align) {
    return Relocation{Kind::Address, 64, align, {{10, 12 - align, align}}};
  };
  switch (type) {
  case ELF::R_AARCH64_CALL26:
  case ELF::R_AARCH64_JUMP26:
    return relative(28, 26);
  case ELF::R_AARCH64_CONDBR19:
  case ELF::R_AARCH64_LD_PREL_LO19:
    return relative(21, 19);
  case ELF::R_AARCH64_TSTBR14:
    return relative(16, 14);
  case ELF::R_AARCH64_ADR_PREL_LO21:
    return Relocation{Kind::Distance, 21, 0, {{5, 19, 2}, {29, 2, 0}}};
  case ELF::R_AARCH64_ADR_PREL_PG_HI21:
  case ELF::R_AARCH64_ADR_GOT_PAGE:
    return Relocation{Kind::PageDistance, 33, 12, {{5, 19, 14}, {29, 2, 12}}};
  case ELF::R_AARCH64_ADD_ABS_LO12_NC:
  case ELF::R_AARCH64_LDST8_ABS_LO12_NC:
    return offset(0);
  case ELF::R_AARCH64_LDST16_ABS_LO12_NC:
    return offset(1);
  case ELF::R_AARCH64_LDST32_ABS_LO12_NC:
    return offset(2);
  case ELF::R_AARCH64_LDST64_ABS_LO12_NC:
  case ELF::R_AARCH64_LD64_GOT_LO12_NC:
    return offset(3);
  case ELF::R_AARCH64_LDST128_ABS_LO12_NC:
    return offset(4);
  }
  return std::nullopt;
}

/// Returns the value and the field of a relocation type of x86-64, whose field
/// has its lowest bit at `bit` of the instruction.
static std::optional<Relocation> describeX86(uint64_t type, unsigned bit) {
  switch (type) {
  case ELF::R_X86_64_PC32:
  case ELF::R_X86_64_PLT32:
  case ELF::R_X86_64_GOTPCREL:
  case ELF::R_X86_64_GOTPCRELX:
  case ELF::R_X86_64_REX_GOTPCRELX:
    return Relocation{Relocation::Kind::Distance, 32, 0, {{bit, 32, 0}}};
  }
  return std::nullopt;
}

/// Whether a relocation refers to the entry of its symbol in the global offset
/// table.
static bool refersToGOT(Triple::ArchType arch, uint64_t type) {
  if (arch == Triple::aarch64)
    return type == ELF::R_AARCH64_ADR_GOT_PAGE ||
           type == ELF::R_AARCH64_LD64_GOT_LO12_NC;
  return type == ELF::R_X86_64_GOTPCREL || type == ELF::R_X86_64_GOTPCRELX ||
         type == ELF::R_X86_64_REX_GOTPCRELX;
}

Expected<Relocation>
isakit::readRelocation(const object::ELFObjectFileBase &file,
                       const object::RelocationRef &relocation,
                       uint64_t address, unsigned size) {
  Triple::ArchType arch = file.getArch();
  uint64_t type = relocation.getType();
  uint64_t at = relocation.getOffset() - address;
  SmallString<32> name;
  relocation.getTypeName(name);
  auto error = [&](const Twine &message) {
    return createStringError(inconvertibleErrorCode(),
                             "the relocation " + name + " " + message);
  };
  std::optional<Relocation> result;
  if (arch == Triple::aarch64)
    result = describeAArch64(type);
  else if (arch == Triple::x86_64)
    result = describeX86(type, 8 * at);
  if (!result)
    return error("is not supported, pass a linked file");
  if (arch == Triple::aarch64 && at != 0)
    return error("is not at the start of an instruction");
  for (const Relocation::Field &field : result->fields)
    if (field.bit + field.width > 8 * size)
      return error("is not in one instruction");
  Expected<int64_t> addend = object::ELFRelocationRef(relocation).getAddend();
  if (!addend)
    return addend.takeError();
  result->addend = *addend;
  // The program counter of an x86-64 instruction is at its end, and the
  // relocation measures the distance from the field.
  if (arch == Triple::x86_64) {
    result->origin = size;
    result->addend += size - at;
  }
  result->got = refersToGOT(arch, type);
  // Linkers disagree on whether the addend moves the entry or its contents.
  if (arch == Triple::aarch64 && result->got && result->addend != 0)
    return error("has an addend, pass a linked file");

  object::symbol_iterator symbol = relocation.getSymbol();
  if (symbol == file.symbol_end())
    return error("has no symbol");
  Expected<StringRef> symbolName = symbol->getName();
  if (!symbolName)
    return symbolName.takeError();
  result->symbol = symbolName->str();
  result->index = symbol->getRawDataRefImpl().d.b;

  // A linker places the strings and constants of a mergeable section one by
  // one, so that every offset from the start of the section is a symbol of its
  // own.
  Expected<object::section_iterator> section = symbol->getSection();
  if (!section)
    return section.takeError();
  if (object::ELFSymbolRef(*symbol).getELFType() == ELF::STT_SECTION &&
      *section != file.section_end() &&
      object::ELFSectionRef(**section).getFlags() & ELF::SHF_MERGE) {
    if (arch == Triple::x86_64)
      return error("refers to a mergeable section, pass a linked file");
    result->symbol += "+0x" + utohexstr(*addend, /*LowerCase=*/true);
    result->addend = 0;
  }
  return *result;
}
