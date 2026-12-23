//===- Assembler.cpp - Assembly of single instructions --------------------===//
//
// The source is parsed by the assembly parser of the target into a streamer
// that encodes each instruction as it arrives. An instruction whose encoding
// needs a fixup refers to the address of a symbol, which is unknown without a
// layout, so it is an error, as is a directive that emits data.
//
//===----------------------------------------------------------------------===//

#include "Assembler.h"

#include "llvm/MC/MCAsmInfo.h"
#include "llvm/MC/MCCodeEmitter.h"
#include "llvm/MC/MCContext.h"
#include "llvm/MC/MCFixup.h"
#include "llvm/MC/MCInst.h"
#include "llvm/MC/MCInstrInfo.h"
#include "llvm/MC/MCObjectFileInfo.h"
#include "llvm/MC/MCParser/MCAsmParser.h"
#include "llvm/MC/MCParser/MCTargetAsmParser.h"
#include "llvm/MC/MCRegisterInfo.h"
#include "llvm/MC/MCStreamer.h"
#include "llvm/MC/MCSubtargetInfo.h"
#include "llvm/MC/MCTargetOptions.h"
#include "llvm/MC/TargetRegistry.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/TargetSelect.h"
#include "llvm/TargetParser/RISCVISAInfo.h"
#include "llvm/TargetParser/Triple.h"

#include <mutex>
#include <optional>

using namespace llvm;

namespace {
/// A streamer that keeps the encoding of each instruction.
class EncodingStreamer : public MCStreamer {
public:
  EncodingStreamer(MCContext &context, MCCodeEmitter &emitter)
      : MCStreamer(context), emitter(emitter) {}

  bool emitSymbolAttribute(MCSymbol *, MCSymbolAttr) override { return true; }
  void emitCommonSymbol(MCSymbol *, uint64_t, Align) override {}

  void emitInstruction(const MCInst &inst,
                       const MCSubtargetInfo &sti) override {
    MCStreamer::emitInstruction(inst, sti);
    SmallVector<char, 16> code;
    SmallVector<MCFixup, 4> fixups;
    emitter.encodeInstruction(inst, code, fixups, sti);
    if (!fixups.empty() && !symbolic)
      symbolic = instructions.size() + 1;
    instructions.emplace_back(code.begin(), code.end());
  }

  void emitBytes(StringRef) override { data = true; }
  void emitValueImpl(const MCExpr *, unsigned, SMLoc) override { data = true; }
  void emitFill(const MCExpr &, uint64_t, SMLoc) override { data = true; }

  std::vector<std::vector<uint8_t>> instructions;
  /// The position, from 1, of the first instruction that refers to the
  /// address of a symbol.
  std::optional<size_t> symbolic;
  bool data = false;

private:
  MCCodeEmitter &emitter;
};
} // namespace

/// Returns the subtarget features of the assembler of an architecture.
static Expected<std::string> features(StringRef arch) {
  if (arch == "aarch64")
    return std::string("+all");
  if (!arch.starts_with("riscv"))
    return std::string();
  // RV32 has no profile, so it takes the scalar extensions of its hart.
  StringRef extensions =
      arch == "riscv64" ? "rva23u64"
                        : "rv32gc_zba_zbb_zbs_zicond_zcb_zimop_zcmop_zfa_"
                          "zfhmin_zicbom_zicbop_zicboz_zihintpause_"
                          "zihintntl_zawrs";
  Expected<std::unique_ptr<RISCVISAInfo>> info =
      RISCVISAInfo::parseArchString(extensions, false);
  if (!info)
    return info.takeError();
  std::string text = "+exact-asm";
  for (const std::string &feature : (*info)->toFeatures())
    text += "," + feature;
  return text;
}

Expected<std::vector<std::vector<uint8_t>>>
isakit::assemble(StringRef arch, StringRef source, StringRef name) {
  auto error = [](const Twine &message) {
    return createStringError(inconvertibleErrorCode(), message);
  };
  static std::once_flag initialized;
  std::call_once(initialized, [] {
    InitializeAllTargetInfos();
    InitializeAllTargetMCs();
    InitializeAllAsmParsers();
  });
  if (arch != "aarch64" && arch != "riscv32" && arch != "riscv64" &&
      arch != "x86_64")
    return error("no assembler for the architecture " + arch);
  Triple triple(arch + "-unknown-linux-gnu");
  std::string message;
  const Target *target = TargetRegistry::lookupTarget(triple, message);
  if (!target)
    return error("isakit was built without the " + arch +
                 " target of LLVM, which assembles --asm");
  Expected<std::string> featureString = features(arch);
  if (!featureString)
    return featureString.takeError();

  MCTargetOptions options;
  std::unique_ptr<MCRegisterInfo> registers(target->createMCRegInfo(triple));
  std::unique_ptr<MCAsmInfo> asmInfo(
      target->createMCAsmInfo(*registers, triple, options));
  StringRef cpu = arch == "x86_64" ? "diamondrapids" : "";
  std::unique_ptr<MCSubtargetInfo> subtarget(
      target->createMCSubtargetInfo(triple, cpu, *featureString));
  std::unique_ptr<MCInstrInfo> instrInfo(target->createMCInstrInfo());
  if (!registers || !asmInfo || !subtarget || !instrInfo)
    return error("cannot create the assembler for " + arch);

  SourceMgr sourceMgr;
  sourceMgr.AddNewSourceBuffer(MemoryBuffer::getMemBufferCopy(source, name),
                               SMLoc());
  MCContext context(triple, *asmInfo, *registers, *subtarget, &sourceMgr);
  std::unique_ptr<MCObjectFileInfo> objectFileInfo(
      target->createMCObjectFileInfo(context, false));
  context.setObjectFileInfo(objectFileInfo.get());
  std::unique_ptr<MCCodeEmitter> emitter(
      target->createMCCodeEmitter(*instrInfo, context));
  if (!emitter)
    return error("cannot create the assembler for " + arch);

  EncodingStreamer streamer(context, *emitter);
  target->createNullTargetStreamer(streamer);
  std::unique_ptr<MCAsmParser> parser(
      createMCAsmParser(sourceMgr, context, streamer, *asmInfo));
  std::unique_ptr<MCTargetAsmParser> targetParser(
      target->createMCAsmParser(*subtarget, *parser, *instrInfo));
  if (!targetParser)
    return error("cannot create the assembler for " + arch);
  parser->setTargetParser(*targetParser);
  // Dialect 1 of the x86 assembly parser is Intel syntax.
  if (arch == "x86_64" && !source.contains('%'))
    parser->setAssemblerDialect(1);
  if (parser->Run(false) || context.hadError())
    return error("cannot assemble " + name);
  if (streamer.data)
    return error(name + " emits data, which is not an instruction");
  if (streamer.symbolic)
    return error("instruction " + Twine(*streamer.symbolic) + " of " + name +
                 " refers to the address of a symbol, give the offset as a "
                 "number");
  if (streamer.instructions.empty())
    return error(name + " has no instruction");
  return std::move(streamer.instructions);
}
