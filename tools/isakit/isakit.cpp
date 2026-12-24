//===- isakit.cpp - The isakit driver -------------------------------------===//
//
// Runs the pipeline from a specification to a model in one process. A
// specification given with --spec is a typed ASL AST serialized by aslref or a
// module of dynamic IR, and is specialized under the configuration given with
// --config. A specification given with --target is found in the sysroot
// together with its encoding tree. An input given without a flag is a module
// of static IR. Instructions given with --inst or --asm are specialized under
// the linux-user configuration of the target unless --config names another.
// The backend is chosen with --emit or from the extension of the output.
//
//===----------------------------------------------------------------------===//

#include "isakit/ASL/Import.h"
#include "isakit/ASL/Reader.h"
#include "isakit/C/Emitter.h"
#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"
#include "isakit/Intel/Import.h"
#include "isakit/Intel/Reader.h"
#include "isakit/Lean/Emitter.h"
#include "isakit/Model/Model.h"
#include "isakit/SMT/Emitter.h"
#include "isakit/Sail/Import.h"
#include "isakit/Sail/Reader.h"
#include "isakit/Specialize/Config.h"
#include "isakit/Specialize/Encodings.h"
#include "isakit/Specialize/Evaluator.h"
#include "isakit/Specialize/PartialEvaluator.h"
#include "isakit/Support/Version.h"

#include "Assembler.h"
#include "Relocations.h"
#include "X86Length.h"

#include "circt/Dialect/Comb/CombDialect.h"
#include "circt/Dialect/HW/HWDialect.h"
#include "mlir/Bytecode/BytecodeWriter.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlow.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/Diagnostics.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/Verifier.h"
#include "mlir/Parser/Parser.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/BinaryFormat/MsgPackReader.h"
#include "llvm/Object/ELFObjectFile.h"
#include "llvm/Object/ObjectFile.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Endian.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/Process.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/ToolOutputFile.h"
#include "llvm/Support/WithColor.h"

#include <chrono>
#include <map>
#include <optional>

using namespace llvm;

namespace {
enum class EmitKind { Default, MLIR, Lean, LeanState, SMT, C };
} // namespace

static cl::OptionCategory category("isakit options");

static cl::opt<std::string>
    inputFilename(cl::Positional, cl::desc("<static IR>"), cl::cat(category));

static cl::opt<std::string>
    specFilename("spec",
                 cl::desc("Specification to specialize, as a serialized ASL "
                          "AST (.msgpack) or dynamic IR (.mlir, .mlirbc)"),
                 cl::value_desc("file"), cl::cat(category));

static cl::opt<std::string>
    target("target",
           cl::desc("Specification in the sysroot, as an architecture with an "
                    "optional release, which selects the newest release when "
                    "omitted"),
           cl::value_desc("arch[-release]"), cl::cat(category));

static cl::opt<std::string> configFilename("config",
                                           cl::desc("Configuration file"),
                                           cl::value_desc("file"),
                                           cl::cat(category));

static cl::opt<EmitKind>
    emit("emit", cl::desc("Output to produce"), cl::init(EmitKind::Default),
         cl::values(clEnumValN(EmitKind::MLIR, "mlir", "Static IR"),
                    clEnumValN(EmitKind::Lean, "lean", "Lean model"),
                    clEnumValN(EmitKind::LeanState, "lean-state",
                               "Lean module of the state that the "
                               "configuration declares, for --lean-state"),
                    clEnumValN(EmitKind::SMT, "smt", "SMT-LIB relation"),
                    clEnumValN(EmitKind::C, "c", "C model")),
         cl::cat(category));

static cl::opt<std::string> outputFilename("o", cl::desc("Output file"),
                                           cl::value_desc("file"),
                                           cl::init("-"), cl::cat(category));

static cl::opt<std::string> ns("namespace",
                               cl::desc("Namespace of the Lean model"),
                               cl::init("Model"), cl::cat(category));

static cl::opt<unsigned>
    leanTests("lean-tests",
              cl::desc("Append this many checks against the static IR to the "
                       "Lean model"),
              cl::init(0), cl::cat(category));

static cl::opt<std::string>
    leanState("lean-state",
              cl::desc("Take the state of the Lean model from this module, "
                       "which --emit=lean-state writes with a namespace of "
                       "the same name"),
              cl::value_desc("module"), cl::init(""), cl::cat(category));

static cl::opt<std::string> encodingsFilename(
    "encodings",
    cl::desc("Encoding tree for the selections of the configuration and "
             "--select"),
    cl::value_desc("filename"), cl::cat(category));

static cl::opt<std::string>
    smtRoot("root",
            cl::desc("Root of the SMT-LIB relation, which may be omitted when "
                     "the configuration has one"),
            cl::init(""), cl::cat(category));

static cl::opt<unsigned>
    smtSteps("steps",
             cl::desc("Number of steps of the SMT-LIB step relation"),
             cl::init(1), cl::cat(category));

static cl::opt<bool> flatMemory(
    "flat-memory",
    cl::desc("Make the environment of the SMT-LIB relation a flat memory of "
             "bytes that the memory accesses read and write"),
    cl::cat(category));

static cl::opt<std::string>
    smtPrefix("smt-prefix",
              cl::desc("Prefix of every symbol of the SMT-LIB relation"),
              cl::init(""), cl::cat(category));

static cl::list<std::string>
    selections("select",
               cl::desc("Select the encodings of a pattern or a name, besides "
                        "those of the configuration"),
               cl::value_desc("pattern or name"), cl::cat(category));

static cl::list<std::string> instOption(
    "inst",
    cl::desc("Select an instruction in hexadecimal, as the value of its word "
             "for AArch64 and RISC-V or as its bytes in memory order for "
             "x86-64, in place of the selections of the configuration"),
    cl::value_desc("hex"), cl::cat(category));

static cl::list<std::string>
    asmOption("asm",
              cl::desc("Select the instructions of assembly text, in place "
                       "of the selections of the configuration"),
              cl::value_desc("text"), cl::cat(category));

static cl::opt<bool>
    listRoots("list",
              cl::desc("Print the roots of the configuration and --select, "
                       "and exit"),
              cl::cat(category));

static cl::opt<std::string> encodingsOf(
    "encodings-of",
    cl::desc("Print the encodings of the tree that a pattern selects, or the "
             "encoding, encoding class, or group of a name, and exit"),
    cl::value_desc("pattern or name"), cl::cat(category));

static cl::opt<std::string>
    programFilename("program",
                    cl::desc("AArch64, RISC-V, or x86-64 ELF file whose "
                             "functions --symbol the Lean or SMT model runs, "
                             "with one root for each instruction"),
                    cl::value_desc("file"), cl::cat(category));

static cl::list<std::string> programSymbols(
    "symbol",
    cl::desc("Function of the --program file, given once for each function "
             "of a program of several functions of one section, whose "
             "offsets are from the first"),
    cl::value_desc("name"), cl::cat(category));

static cl::opt<std::string>
    leanProject("lean-project",
                cl::desc("Write the Lean model into a Lake project in this "
                         "directory"),
                cl::value_desc("dir"), cl::cat(category));

static cl::opt<std::string>
    cProject("c-project",
             cl::desc("Write the C model, a runtime, and a Makefile into "
                      "this directory"),
             cl::value_desc("dir"), cl::cat(category));

enum class Runtime { User, System };

static cl::opt<Runtime> cRuntime(
    "c-runtime", cl::desc("Runtime of --c-project"),
    cl::values(clEnumValN(Runtime::User, "user",
                          "runs a Linux program in user mode (default)"),
               clEnumValN(Runtime::System, "system",
                          "runs a bare-metal program or an operating system")),
    cl::init(Runtime::User), cl::cat(category));

static cl::opt<unsigned>
    cParts("c-parts",
           cl::desc("Spread the roots of the C model over this many files, "
                    "16 by default for --c-project and 1 otherwise"),
           cl::init(1), cl::cat(category));

static cl::opt<unsigned>
    cChecks("c-checks",
            cl::desc("Write a program with this many checks of the C model "
                     "against the static IR"),
            cl::init(0), cl::cat(category));

static cl::opt<unsigned>
    check("check",
          cl::desc("Compare each root with interpreter mode on this many "
                   "random inputs"),
          cl::init(0), cl::cat(category));

static cl::opt<uint64_t> seed("seed", cl::desc("Seed of the random inputs"),
                              cl::init(1), cl::cat(category));

static cl::opt<bool> noSimplify("no-simplify",
                                cl::desc("Keep the static IR as built"),
                                cl::cat(category));

static cl::opt<bool>
    run("run", cl::desc("Run main of the specification in interpreter mode"),
        cl::cat(category));

static cl::opt<std::string>
    saveTemps("save-temps",
              cl::desc("Write the intermediate modules to this directory, or "
                       "to the current directory"),
              cl::value_desc("dir"), cl::ValueOptional, cl::cat(category));

static cl::opt<bool>
    printCommands("###",
                  cl::desc("Print the commands of the developer tools that "
                           "reproduce this run, without running it"),
                  cl::cat(category));

static cl::opt<bool> verbose("v",
                             cl::desc("Print the resources used and the time "
                                      "of each stage"),
                             cl::cat(category));

static cl::opt<std::string>
    resourceDirOption("resource-dir",
                      cl::desc("Directory of the installed resources"),
                      cl::value_desc("dir"), cl::cat(category));

static cl::opt<bool>
    printResourceDir("print-resource-dir",
                     cl::desc("Print the directory of the installed resources"),
                     cl::cat(category));

static cl::opt<std::string>
    sysrootOption("sysroot",
                  cl::desc("Directory of the specifications that --target "
                           "selects"),
                  cl::value_desc("dir"), cl::cat(category));

static cl::opt<bool>
    printSysroot("print-sysroot",
                 cl::desc("Print the directory of the specifications that "
                          "--target selects"),
                 cl::cat(category));

static int error(const Twine &message) {
  WithColor::error(errs(), "isakit") << message << "\n";
  return 1;
}

static bool fail(const Twine &message) {
  error(message);
  return false;
}

/// Returns the directory of the installed resources, which is share/isakit
/// next to the directory of the executable unless --resource-dir or
/// ISAKIT_RESOURCE_DIR names another.
static std::string getResourceDir(StringRef executable) {
  if (!resourceDirOption.empty())
    return resourceDirOption;
  std::optional<std::string> dir = sys::Process::GetEnv("ISAKIT_RESOURCE_DIR");
  if (dir && !dir->empty())
    return *dir;
  SmallString<256> path(
      sys::path::parent_path(sys::path::parent_path(executable)));
  sys::path::append(path, "share", "isakit");
  return std::string(path);
}

/// Returns the sysroot, which is the sysroot directory of the resource
/// directory unless --sysroot or ISAKIT_SYSROOT names another.
static std::string getSysroot(StringRef resourceDir) {
  if (!sysrootOption.empty())
    return sysrootOption;
  std::optional<std::string> dir = sys::Process::GetEnv("ISAKIT_SYSROOT");
  if (dir && !dir->empty())
    return *dir;
  SmallString<256> path(resourceDir);
  sys::path::append(path, "sysroot");
  return std::string(path);
}

namespace {
/// The files of a target in the sysroot. The tree is empty when the target
/// has no encoding tree.
struct TargetFiles {
  std::string name;
  std::string spec;
  std::string tree;
};
} // namespace

/// Finds the files of --target in the directory of its architecture in the
/// sysroot. The specification of release R of architecture A is A-R.msgpack
/// and its encoding tree is A-R-encodings.json. Releases sort by name, so that
/// an architecture alone selects its newest release.
static std::optional<TargetFiles> findTarget(StringRef sysroot) {
  StringRef arch = StringRef(target).split('-').first;
  SmallString<256> dir(sysroot);
  sys::path::append(dir, arch);
  TargetFiles files;
  files.name = target;
  if (arch == target) {
    std::error_code ec;
    for (sys::fs::directory_iterator it(dir, ec), end; it != end && !ec;
         it.increment(ec)) {
      StringRef name = sys::path::filename(it->path());
      if (name.consume_front(arch) && name.starts_with("-") &&
          name.consume_back(".msgpack") && name.size() > 1)
        files.name = std::max(files.name, (arch + name).str());
    }
    if (files.name == arch) {
      error("the sysroot " + sysroot + " has no release of " + arch);
      return std::nullopt;
    }
  }
  SmallString<256> spec(dir), tree(dir);
  sys::path::append(spec, files.name + ".msgpack");
  sys::path::append(tree, files.name + "-encodings.json");
  if (!sys::fs::exists(spec)) {
    error("the sysroot " + sysroot + " has no target " + files.name);
    return std::nullopt;
  }
  files.spec = std::string(spec);
  if (sys::fs::exists(tree))
    files.tree = std::string(tree);
  return files;
}

static bool isBytecodeFile(StringRef path) {
  return sys::path::extension(path) == ".mlirbc";
}

static bool isMLIRFile(StringRef path) {
  return sys::path::extension(path) == ".mlir" || isBytecodeFile(path);
}

static bool isSMTFile(StringRef path) {
  return sys::path::extension(path) == ".smt2";
}

static bool isCFile(StringRef path) {
  return sys::path::extension(path) == ".c";
}

/// Returns whether a name is a Lean identifier that can name a module.
static bool isLeanModuleName(StringRef name) {
  return !name.empty() && (isAlpha(name.front()) || name.front() == '_') &&
         llvm::all_of(name, [](char c) { return isAlnum(c) || c == '_'; });
}

namespace {
/// Prints the time of each stage with -v.
class StageTimer {
public:
  explicit StageTimer(StringRef name)
      : name(name), start(std::chrono::steady_clock::now()) {}
  ~StageTimer() {
    if (!verbose)
      return;
    std::chrono::duration<double> elapsed =
        std::chrono::steady_clock::now() - start;
    errs() << "  " << name;
    errs().indent(name.size() < 16 ? 16 - name.size() : 1);
    errs() << format("%.2fs", elapsed.count()) << "\n";
  }

private:
  StringRef name;
  std::chrono::steady_clock::time_point start;
};
} // namespace

/// Returns the name of an intermediate file of --save-temps or -###.
static std::string tempPath(StringRef suffix) {
  StringRef stem = "isakit";
  if (!leanProject.empty())
    stem = ns;
  else if (!cProject.empty())
    stem = "model";
  else if (outputFilename != "-")
    stem = sys::path::stem(outputFilename);
  else if (!configFilename.empty())
    stem = sys::path::stem(configFilename);
  SmallString<256> path(saveTemps);
  sys::path::append(path, stem + suffix);
  return std::string(path);
}

/// Returns the path of the source file of the C model, from which the paths
/// of its header, its other parts, and its checks follow.
static std::string cSource() {
  if (cProject.empty())
    return outputFilename;
  SmallString<256> path(cProject);
  sys::path::append(path, "model.c");
  return std::string(path);
}

/// Returns the path of a file of the C model: the source with the extension
/// replaced by a suffix.
static std::string cPath(StringRef suffix) {
  SmallString<256> path(cSource());
  sys::path::replace_extension(path, "");
  return (path + suffix).str();
}

static unsigned cPartCount() {
  return cParts.getNumOccurrences() || cProject.empty() ? cParts : 16;
}

static std::string leanProjectModel() {
  SmallString<256> path(leanProject);
  sys::path::append(path, ns + ".lean");
  return std::string(path);
}

/// Prints an argument of a shell command, in single quotes unless every
/// character is one the shell takes literally.
static void printShellArg(StringRef arg) {
  bool plain = !arg.empty() && llvm::all_of(arg, [](char c) {
    return isAlnum(c) || StringRef("_-+=/.,:@%").contains(c);
  });
  if (plain) {
    outs() << arg;
    return;
  }
  outs() << "'";
  for (char c : arg) {
    if (c == '\'')
      outs() << "'\\''";
    else
      outs() << c;
  }
  outs() << "'";
}

namespace {
/// A function of an ELF file and its instructions.
struct Function {
  std::string name;
  uint64_t address;
  uint64_t size;
  /// The index of the section of the function.
  uint64_t section;
  std::vector<isakit::lean::Instruction> instructions;
};
} // namespace

/// Reads the instructions of a function of an AArch64, RISC-V, or x86-64 ELF
/// file, each at its offset from the start of the function. An AArch64 or
/// RISC-V instruction has a window of 32 bits. A RISC-V instruction is 16 bits
/// when its two lowest bits are not both set, and is then the low half of its
/// window. An x86-64 instruction occupies the low bytes of a window of 15
/// bytes, the first in the least significant byte, with zero past its end. An
/// instruction of an object file has its relocation, and zero in the fields
/// that the linker writes.
static Expected<Function> readFunction(StringRef path, StringRef name) {
  using namespace llvm::object;
  auto error = [&](const Twine &message) {
    return createStringError(inconvertibleErrorCode(), path + ": " + message);
  };
  Expected<OwningBinary<ObjectFile>> binary =
      ObjectFile::createObjectFile(path);
  if (!binary)
    return binary.takeError();
  const ObjectFile &file = *binary->getBinary();
  auto *elf = dyn_cast<ELFObjectFileBase>(&file);
  Triple::ArchType arch = file.getArch();
  if (!elf || (arch != Triple::aarch64 && arch != Triple::riscv32 &&
               arch != Triple::riscv64 && arch != Triple::x86_64))
    return error("not a little-endian AArch64, RISC-V, or x86-64 ELF file");
  bool riscv = arch == Triple::riscv32 || arch == Triple::riscv64;
  bool x86 = arch == Triple::x86_64;
  unsigned align = x86 ? 1 : riscv ? 2 : 4;
  for (const ELFSymbolRef &symbol : elf->symbols()) {
    Expected<StringRef> symbolName = symbol.getName();
    if (!symbolName)
      return symbolName.takeError();
    if (*symbolName != name)
      continue;
    Expected<uint64_t> address = symbol.getAddress();
    if (!address)
      return address.takeError();
    Expected<section_iterator> section = symbol.getSection();
    if (!section)
      return section.takeError();
    if (*section == file.section_end())
      return error("the symbol " + name + " is not defined");
    uint64_t size = symbol.getSize();
    uint64_t start = *address - (*section)->getAddress();
    Expected<StringRef> contents = (*section)->getContents();
    if (!contents)
      return contents.takeError();
    if (size == 0)
      return error("the symbol " + name + " has no size");
    if (size % align || start % align || start + size > contents->size())
      return error("the function " + name +
                   " does not span whole instructions of its section");
    // The relocations by their offset in the function. A linked file has them
    // applied.
    std::map<uint64_t, RelocationRef> relocations;
    for (const SectionRef &other : file.sections()) {
      if (elf->getEType() != ELF::ET_REL)
        break;
      Expected<section_iterator> relocated = other.getRelocatedSection();
      if (!relocated)
        return relocated.takeError();
      if (*relocated != *section)
        continue;
      for (const RelocationRef &relocation : other.relocations()) {
        uint64_t offset = relocation.getOffset();
        if (offset < start || offset >= start + size)
          continue;
        if (!relocations.try_emplace(offset - start, relocation).second)
          return error(
              "the function " + name + " has several relocations at offset 0x" +
              utohexstr(offset - start, true) + ", pass a linked file");
      }
    }
    Function function{name.str(), *address, size, (*section)->getIndex(), {}};
    const char *data = contents->data() + start;
    auto add = [&](uint64_t offset, const APInt &window,
                   unsigned bits) -> Error {
      function.instructions.push_back({offset, window, bits, "", ""});
      isakit::lean::Instruction &inst = function.instructions.back();
      auto first = relocations.lower_bound(offset);
      auto last = relocations.lower_bound(offset + bits / 8);
      if (first == last)
        return Error::success();
      std::string place = "the function " + name.str() + " at offset 0x" +
                          utohexstr(first->first, true) + ": ";
      if (std::next(first) != last)
        return error(place + "several relocations in one instruction, pass a "
                             "linked file");
      Expected<isakit::model::Relocation> relocation =
          isakit::readRelocation(*elf, first->second, start + offset, bits / 8);
      if (!relocation)
        return error(place + toString(relocation.takeError()));
      inst.relocation = std::move(*relocation);
      // Linkers disagree on whether they replace the bits of a field.
      if (inst.window.intersects(inst.fieldMask()))
        return error(place + "the field of the relocation is not zero, pass a "
                             "linked file");
      return Error::success();
    };
    for (uint64_t offset = 0; offset < size;) {
      if (x86) {
        ArrayRef<uint8_t> rest(
            reinterpret_cast<const uint8_t *>(data) + offset, size - offset);
        std::optional<unsigned> length = isakit::x86InstructionLength(rest);
        if (!length)
          return error("the function " + name +
                       " has no complete instruction at offset 0x" +
                       utohexstr(offset, true));
        APInt window(120, 0);
        for (unsigned i = 0; i < *length; ++i)
          window.insertBits(rest[i], 8 * i, 8);
        if (Error e = add(offset, window, 8 * *length))
          return e;
        offset += *length;
        continue;
      }
      uint32_t word;
      uint16_t half = support::endian::read16le(data + offset);
      if (riscv && (half & 0x1f) == 0x1f)
        return error("the function " + name +
                     " has an instruction longer than 32 bits at offset 0x" +
                     utohexstr(offset, true));
      if (riscv && (half & 3) != 3) {
        word = half;
      } else {
        if (offset + 4 > size)
          return error("the function " + name +
                       " does not span whole instructions of its section");
        word = support::endian::read32le(data + offset);
      }
      if (Error e = add(offset, APInt(32, word), 32))
        return e;
      offset += riscv && (word & 3) != 3 ? 2 : 4;
    }
    return function;
  }
  return error("no symbol " + name);
}

/// Returns the bytes of an instruction in hexadecimal, in memory order.
static std::string instructionBytes(const isakit::lean::Instruction &inst,
                                    StringRef separator = "") {
  std::string text;
  for (unsigned i = 0; i < inst.bits / 8; ++i) {
    if (i)
      text += separator;
    text += utohexstr(inst.window.extractBitsAsZExtValue(8, 8 * i), true, 2);
  }
  return text;
}

/// Returns the name of the root of an instruction of a program, from its word
/// of 32 bits or from its bytes.
static std::string instructionRootName(const isakit::lean::Instruction &inst) {
  if (inst.window.getBitWidth() == 32)
    return "w" + utohexstr(inst.window.getZExtValue(), true, 8);
  return "x" + instructionBytes(inst);
}

/// Returns whether a pattern matches only some of the values that a linker can
/// write into an instruction.
static bool fixesField(StringRef pattern,
                       const isakit::lean::Instruction &inst) {
  unsigned width = inst.window.getBitWidth();
  APInt open = inst.fieldMask();
  if (pattern.size() != width || open.isZero())
    return false;
  bool fixes = false;
  for (unsigned i = 0; i < width; ++i) {
    char bit = pattern[width - 1 - i];
    if (bit == 'x')
      continue;
    if (open[i])
      fixes = true;
    else if ((bit == '1') != inst.window[i])
      return false;
  }
  return fixes;
}

/// Returns a description of an instruction for a warning.
static std::string describeInstruction(const isakit::lean::Instruction &inst) {
  if (inst.window.getBitWidth() == 32)
    return "the word 0x" + utohexstr(inst.window.getZExtValue(), true, 8);
  return "the instruction " + instructionBytes(inst, " ");
}

/// Returns whether a window matches a pattern of one character among 0, 1,
/// and x for each bit, most significant bit first.
static bool matchesPattern(StringRef pattern, const APInt &window) {
  unsigned width = window.getBitWidth();
  if (pattern.size() != width)
    return false;
  for (unsigned i = 0; i < width; ++i) {
    char bit = window[width - 1 - i] ? '1' : '0';
    if (pattern[i] != 'x' && pattern[i] != bit)
      return false;
  }
  return true;
}

/// Returns the pattern of the instruction window that fixes the bits an
/// instruction occupies, other than those that a linker writes.
static std::string instructionPattern(const isakit::lean::Instruction &inst) {
  unsigned width = inst.window.getBitWidth();
  APInt open = inst.fieldMask();
  std::string pattern;
  for (int bit = width - 1; bit >= 0; --bit)
    pattern += unsigned(bit) >= inst.bits || open[bit] ? 'x'
               : inst.window[bit]                      ? '1'
                                                       : '0';
  return pattern;
}

/// Returns the function of every encoding of a tree of variable-length
/// instructions, or an empty string when the instructions are words of 32
/// bits or the functions differ.
static Expected<std::string>
treeDecoder(const isakit::spec::EncodingTree &tree) {
  Expected<std::vector<const isakit::spec::TreeEncoding *>> all =
      isakit::spec::lookupEncodings(tree, std::string(tree.window, 'x'));
  if (!all)
    return all.takeError();
  if (tree.window == 32 || all->empty())
    return std::string();
  for (const isakit::spec::TreeEncoding *e : *all)
    if (e->function != all->front()->function)
      return std::string();
  return all->front()->function;
}

/// Adds a selection of an instruction, under the classes and exclusions of a
/// configuration, as a root named `name`, and returns the name of the
/// encoding it selects. In a tree of variable-length instructions whose
/// encodings all have the function `decoder`, an instruction that selects no
/// encoding and that no excluded pattern of the configuration matches has a
/// root of that function instead, which runs the decode of the
/// specification on its bytes, and the name returned is that of the
/// function. An instruction with no root returns nothing and sets `reason`.
static std::optional<std::string>
selectInstruction(isakit::spec::Config &config,
                  const isakit::spec::EncodingTree &tree, StringRef decoder,
                  const isakit::lean::Instruction &inst, StringRef name,
                  std::string &reason) {
  std::string pattern = instructionPattern(inst);
  isakit::spec::Config alone;
  alone.classes = config.classes;
  alone.excluded = config.excluded;
  alone.excludeUnimplemented = config.excludeUnimplemented;
  alone.features = config.features;
  alone.defaultFeature = config.defaultFeature;
  alone.pinned = config.pinned;
  alone.selections.push_back({pattern, name.str()});
  if (Error e = isakit::spec::expandRoots(alone, tree)) {
    consumeError(std::move(e));
    Expected<std::vector<const isakit::spec::TreeEncoding *>> found =
        isakit::spec::lookupEncodings(tree, pattern);
    bool allocated = found && !found->empty();
    if (!found)
      consumeError(found.takeError());
    bool excluded = llvm::any_of(config.excluded, [&](StringRef x) {
      std::string compact = x.str();
      llvm::erase(compact, ' ');
      return matchesPattern(compact, inst.window);
    });
    if (!allocated && !excluded && !decoder.empty()) {
      config.roots.push_back({name.str(), decoder.str(), pattern, {}, {}, "", {}});
      return decoder.str();
    }
    reason = allocated ? "is left out by the configuration"
                       : "is not an allocated encoding";
    return std::nullopt;
  }
  config.selections.push_back({pattern, name.str()});
  return alone.roots.front().encodingName;
}

/// Adds the selections of --select to the configuration. The instructions of
/// --program and these selections replace those that the configuration has.
static void addSelections(isakit::spec::Config &config) {
  if (!programFilename.empty()) {
    config.selections.clear();
    config.roots.clear();
  }
  for (const std::string &selector : selections)
    config.selections.push_back({selector, ""});
}

/// Reads the functions of --program and adds a selection of each distinct
/// instruction to the configuration. The functions share a section, and the
/// offset of an instruction is from the address of the first function given.
/// The selection of an instruction fixes the bits that it occupies in its
/// window. An instruction that a root of --select or of an instruction with
/// open fields already decodes keeps that root. In a tree of variable-length
/// instructions whose encodings all have one function, which decodes the whole
/// window as X86::Execute does, an instruction that selects no encoding and
/// that no excluded pattern of the configuration matches has a root of that
/// function, which runs the decode of the specification on its bytes, as for a
/// prefix that no form of the tree holds. Otherwise an instruction that selects
/// no encoding of the tree, or one that selects none that the classes and
/// exclusions of the configuration leave in, has no root and warns, and step
/// leaves it undecoded.
static bool addProgram(isakit::spec::Config &config,
                       std::vector<isakit::lean::Instruction> &instructions) {
  if (programSymbols.empty())
    return fail("--program requires --symbol");
  std::vector<Function> functions;
  for (const std::string &name : programSymbols) {
    if (llvm::any_of(functions,
                     [&](const Function &f) { return f.name == name; }))
      return fail("the symbol " + name + " is given twice");
    Expected<Function> read = readFunction(programFilename, name);
    if (!read)
      return fail(toString(read.takeError()));
    if (!functions.empty() && read->section != functions.front().section)
      return fail("the functions " + functions.front().name + " and " + name +
                  " are in different sections");
    functions.push_back(std::move(*read));
  }
  uint64_t base = functions.front().address;
  llvm::sort(functions, [](const Function &a, const Function &b) {
    return a.address < b.address;
  });
  for (size_t i = 1; i < functions.size(); ++i) {
    const Function &prev = functions[i - 1];
    if (prev.address + prev.size > functions[i].address)
      return fail("the functions " + prev.name + " and " + functions[i].name +
                  " overlap");
  }
  if (encodingsFilename.empty())
    return fail(target.empty()
                    ? "--program requires --encodings"
                    : "the target " + target + " has no encoding tree");
  Expected<isakit::spec::EncodingTree> tree =
      isakit::spec::readEncodings(encodingsFilename);
  if (!tree)
    return fail(toString(tree.takeError()));
  unsigned width = functions.front().instructions.front().window.getBitWidth();
  if (tree->window != width ||
      (config.windowDeclared && config.window != width))
    return fail("the instructions of " + programFilename +
                " need an instruction window of " + Twine(width) + " bits");
  isakit::spec::Config existing = config;
  if (Error e = isakit::spec::expandRoots(existing, *tree))
    return fail(toString(std::move(e)));
  Expected<std::string> decoder = treeDecoder(*tree);
  if (!decoder)
    return fail(toString(decoder.takeError()));
  StringMap<std::string> comments;
  // The patterns of instructions with open fields and their descriptions.
  std::vector<std::pair<std::string, std::string>> relocated;
  // Returns the description of an instruction for the listing, adding a
  // selection of an instruction that no root decodes yet.
  auto describe = [&](const Function &f,
                      const isakit::lean::Instruction &inst) -> std::string {
    std::string pattern = instructionPattern(inst);
    auto known = comments.find(pattern);
    if (known != comments.end())
      return known->second;
    std::string &comment = comments[pattern];
    if (!inst.relocation)
      for (const auto &[open, name] : relocated)
        if (matchesPattern(open, inst.window))
          return comment = name;
    for (const isakit::spec::Root &root : existing.roots)
      if (!root.encoding.empty() && !fixesField(root.encoding, inst) &&
          matchesPattern(root.encoding, inst.window) &&
          llvm::none_of(root.exclude, [&](const std::string &x) {
            return matchesPattern(x, inst.window);
          }))
        return comment =
                   root.encodingName.empty() ? root.name : root.encodingName;
    std::string reason;
    std::optional<std::string> selected = selectInstruction(
        config, *tree, *decoder, inst, instructionRootName(inst), reason);
    if (!selected) {
      WithColor::warning(errs(), "isakit")
          << describeInstruction(inst) << " at offset 0x"
          << utohexstr(inst.offset, true) << " of " << f.name << " " << reason
          << "\n";
      return comment;
    }
    if (inst.relocation)
      relocated.emplace_back(pattern, *selected);
    return comment = *selected;
  };
  for (const Function &f : functions)
    for (const isakit::lean::Instruction &inst : f.instructions) {
      if (!inst.relocation)
        continue;
      for (const isakit::spec::Root &root : existing.roots)
        if (fixesField(root.encoding, inst))
          return fail("the selection of " + root.name +
                      " fixes bits that a linker writes at offset 0x" +
                      utohexstr(inst.offset, true) + " of " + f.name);
      describe(f, inst);
    }
  instructions.clear();
  for (const Function &f : functions)
    for (isakit::lean::Instruction inst : f.instructions) {
      inst.comment = describe(f, inst);
      // The bytes of an instruction of variable length are in memory order,
      // which its window literal reverses.
      if (width != 32)
        inst.comment = instructionBytes(inst, " ") +
                       (inst.comment.empty() ? "" : "  " + inst.comment);
      if (inst.relocation)
        inst.comment += (inst.comment.empty() ? "" : "  ") +
                        inst.relocation->symbol +
                        (inst.relocation->got ? " in the GOT" : "");
      if (programSymbols.size() > 1 && inst.offset == 0)
        inst.label = f.name;
      inst.offset += f.address - base;
      instructions.push_back(std::move(inst));
    }
  return true;
}

/// Returns whether --inst or --asm gives instructions.
static bool hasInstructions() {
  return !instOption.empty() || !asmOption.empty();
}

/// Returns the bytes in memory order of an instruction of --inst, which is
/// the value of a word for AArch64 and RISC-V, of 16 bits for a compressed
/// RISC-V instruction, or the bytes in memory order for x86-64.
static Expected<std::vector<uint8_t>> parseInst(StringRef arch,
                                                StringRef text) {
  auto error = [&](const Twine &message) {
    return createStringError(inconvertibleErrorCode(),
                             "--inst " + text + ": " + message);
  };
  std::string digits;
  for (char c : text)
    if (!isSpace(c) && c != '_')
      digits += c;
  StringRef hex(digits);
  hex.consume_front("0x") || hex.consume_front("0X");
  if (hex.empty() || !llvm::all_of(hex, isHexDigit))
    return error("not a hexadecimal number");
  std::vector<uint8_t> bytes;
  if (arch == "x86_64") {
    if (hex.size() % 2)
      return error("not a sequence of whole bytes");
    for (size_t i = 0; i < hex.size(); i += 2)
      bytes.push_back(hexFromNibbles(hex[i], hex[i + 1]));
    return bytes;
  }
  uint64_t word;
  if (hex.getAsInteger(16, word) || word > 0xffffffff)
    return error("larger than 32 bits");
  bool compressed = arch.starts_with("riscv") && (word & 3) != 3;
  if (compressed && word > 0xffff)
    return error("a compressed instruction, whose two lowest bits are not "
                 "both set, has 16 bits");
  for (unsigned i = 0; i < (compressed ? 2 : 4); ++i)
    bytes.push_back(word >> (8 * i));
  return bytes;
}

/// Returns the instruction of its bytes in memory order, in the window of the
/// architecture as readFunction reads it.
static Expected<isakit::lean::Instruction>
makeInstruction(StringRef arch, ArrayRef<uint8_t> bytes) {
  auto error = [&](const Twine &message) {
    std::string text;
    for (uint8_t b : bytes)
      text += (text.empty() ? "" : " ") + utohexstr(b, true, 2);
    return createStringError(inconvertibleErrorCode(),
                             "the bytes " + text + " " + message);
  };
  unsigned width = arch == "x86_64" ? 120 : 32;
  if (arch == "x86_64") {
    std::optional<unsigned> length = isakit::x86InstructionLength(bytes);
    if (!length)
      return error("are not a complete instruction");
    if (*length != bytes.size())
      return error("hold an instruction of " + Twine(*length) + " bytes");
  } else if (arch.starts_with("riscv")) {
    bool compressed = (bytes[0] & 3) != 3;
    if ((bytes[0] & 0x1f) == 0x1f)
      return error("are an instruction longer than 32 bits");
    if (bytes.size() != (compressed ? 2u : 4u))
      return error("are not one instruction");
  } else if (bytes.size() != 4) {
    return error("are not one instruction");
  }
  APInt window(width, 0);
  for (unsigned i = 0; i < bytes.size(); ++i)
    window.insertBits(bytes[i], 8 * i, 8);
  return isakit::lean::Instruction{0, window, unsigned(8 * bytes.size()), "",
                                   ""};
}

/// Replaces the selections and roots of the configuration with a selection
/// of each distinct instruction of --inst and --asm. A root takes the name of
/// its encoding unless an earlier root has it, and then the name of its
/// instruction.
static bool addInstructions(isakit::spec::Config &config) {
  StringRef arch = StringRef(target).split('-').first;
  std::vector<std::vector<uint8_t>> all;
  for (const std::string &text : instOption) {
    Expected<std::vector<uint8_t>> bytes = parseInst(arch, text);
    if (!bytes)
      return fail(toString(bytes.takeError()));
    all.push_back(std::move(*bytes));
  }
  for (const std::string &text : asmOption) {
    Expected<std::vector<std::vector<uint8_t>>> assembled =
        isakit::assemble(arch, text, "--asm");
    if (!assembled)
      return fail(toString(assembled.takeError()));
    llvm::append_range(all, *assembled);
  }
  if (encodingsFilename.empty())
    return fail("the target " + target + " has no encoding tree");
  Expected<isakit::spec::EncodingTree> tree =
      isakit::spec::readEncodings(encodingsFilename);
  if (!tree)
    return fail(toString(tree.takeError()));
  if (config.windowDeclared && config.window != tree->window)
    return fail("the configuration has an instruction window of " +
                Twine(config.window) + " bits and the tree one of " +
                Twine(tree->window) + " bits");
  Expected<std::string> decoder = treeDecoder(*tree);
  if (!decoder)
    return fail(toString(decoder.takeError()));
  config.selections.clear();
  config.roots.clear();
  StringSet<> patterns, names;
  for (ArrayRef<uint8_t> bytes : all) {
    Expected<isakit::lean::Instruction> inst = makeInstruction(arch, bytes);
    if (!inst)
      return fail(toString(inst.takeError()));
    if (!patterns.insert(instructionPattern(*inst)).second)
      continue;
    std::string reason;
    std::optional<std::string> selected = selectInstruction(
        config, *tree, *decoder, *inst, instructionRootName(*inst), reason);
    if (!selected)
      return fail(describeInstruction(*inst) + " " + reason);
    if (*selected != *decoder && names.insert(*selected).second)
      config.selections.back().name.clear();
  }
  return true;
}

/// A line of the tables of --encodings-of and --list.
struct Row {
  std::string name;
  std::string pattern;
  std::vector<std::string> exclude;
  std::string description;
};

/// Returns the title, label, and assembly syntax of an encoding.
static std::string describe(const isakit::spec::TreeEncoding &e) {
  std::string text = e.title;
  if (!e.label.empty())
    text += ", " + e.label;
  if (!e.assembly.empty())
    text += (text.empty() ? "" : "  ") + e.assembly;
  return text;
}

/// Prints rows aligned on their names, each followed by the patterns it
/// excludes.
static void printRows(ArrayRef<Row> rows) {
  size_t width = 0;
  for (const Row &row : rows)
    width = std::max(width, row.name.size());
  for (const Row &row : rows) {
    outs() << left_justify(row.name, width) << "  " << row.pattern;
    if (!row.description.empty())
      outs() << "  " << row.description;
    outs() << "\n";
    for (const std::string &x : row.exclude)
      outs().indent(width + 2) << "except " << x << "\n";
  }
}

/// Prints the encodings that --encodings-of selects, one per line with its
/// pattern, the title and label of its instruction, and its assembly syntax,
/// followed by the patterns its condition excludes.
static int printEncodings() {
  if (encodingsFilename.empty())
    return error(target.empty()
                     ? "--encodings-of requires --encodings"
                     : "the target " + target + " has no encoding tree");
  if (!inputFilename.empty() || !specFilename.empty() ||
      !configFilename.empty() || hasInstructions())
    return error(
        "--encodings-of takes no input, --spec, --config, --inst, or --asm");
  Expected<isakit::spec::EncodingTree> tree =
      isakit::spec::readEncodings(encodingsFilename);
  if (!tree)
    return error(toString(tree.takeError()));
  Expected<std::vector<const isakit::spec::TreeEncoding *>> found =
      isakit::spec::lookupEncodings(*tree, encodingsOf);
  if (!found)
    return error(toString(found.takeError()));
  std::vector<Row> rows;
  for (const isakit::spec::TreeEncoding *e : *found)
    rows.push_back({e->rootName, e->condition.pattern, e->condition.exclude,
                    describe(*e)});
  printRows(rows);
  return 0;
}

/// Prints the roots of the configuration and --select, the expanded roots
/// with their conditions and the instructions of their encodings, and the
/// roots by function with their functions.
static int printList() {
  if (!inputFilename.empty() || !specFilename.empty())
    return error("--list takes no input or --spec");
  if (configFilename.empty() && selections.empty() &&
      programFilename.empty() && !hasInstructions())
    return error(
        "--list requires --config, --select, --program, --inst, or --asm");
  isakit::spec::Config config;
  if (!configFilename.empty()) {
    Expected<isakit::spec::Config> read =
        isakit::spec::readConfig(configFilename);
    if (!read)
      return error(toString(read.takeError()));
    config = std::move(*read);
  }
  addSelections(config);
  if (!programSymbols.empty() && programFilename.empty())
    return error("--symbol requires --program");
  std::vector<isakit::lean::Instruction> instructions;
  if (!programFilename.empty() && !addProgram(config, instructions))
    return 1;
  if (hasInstructions() && !addInstructions(config))
    return 1;
  std::optional<isakit::spec::EncodingTree> tree;
  if (isakit::spec::needsEncodings(config)) {
    if (encodingsFilename.empty())
      return error(target.empty()
                       ? "--list requires --encodings"
                       : "the target " + target + " has no encoding tree");
    Expected<isakit::spec::EncodingTree> read =
        isakit::spec::readEncodings(encodingsFilename);
    if (!read)
      return error(toString(read.takeError()));
    tree = std::move(*read);
    if (Error e = isakit::spec::expandRoots(config, *tree))
      return error(toString(std::move(e)));
  }
  std::vector<Row> rows;
  for (const isakit::spec::Root &root : config.roots) {
    Row row{root.name, root.encoding, root.exclude,
            "function " + root.function};
    if (tree && !root.encodingName.empty())
      for (const isakit::spec::TreeEncoding &e : tree->encodings)
        if (e.rootName == root.encodingName)
          row.description = describe(e);
    rows.push_back(std::move(row));
  }
  printRows(rows);
  return 0;
}

/// Prints the developer tool commands that reproduce the run.
static void printToolCommands(StringRef binDir, EmitKind kind, bool needsTree) {
  auto print = [&](StringRef tool, ArrayRef<std::string> args) {
    SmallString<256> path(binDir);
    sys::path::append(path, tool);
    printShellArg(path);
    for (const std::string &arg : args) {
      outs() << " ";
      printShellArg(arg);
    }
    outs() << "\n";
  };
  if (!saveTemps.empty() && saveTemps != ".") {
    outs() << "mkdir -p ";
    printShellArg(saveTemps);
    outs() << "\n";
  }
  std::string seedArg = std::to_string(seed);
  std::string staticIR = inputFilename;
  if (!specFilename.empty()) {
    std::string dynamicIR = specFilename;
    if (!isMLIRFile(specFilename)) {
      dynamicIR = tempPath(".dynamic.mlir");
      print("isakit-import", {specFilename, "-o", dynamicIR});
    }
    if (run) {
      print("isakit-run", {dynamicIR});
      return;
    }
    bool direct = kind == EmitKind::MLIR && !isBytecodeFile(outputFilename);
    staticIR = direct ? std::string(outputFilename) : tempPath(".static.mlir");
    std::vector<std::string> args = {dynamicIR};
    if (!configFilename.empty())
      args.insert(args.end(), {"--config", configFilename});
    for (const std::string &selector : selections)
      args.insert(args.end(), {"--select", selector});
    if (needsTree)
      args.insert(args.end(), {"--encodings", encodingsFilename});
    if (noSimplify)
      args.push_back("--no-simplify");
    if (check)
      args.insert(args.end(),
                  {"--check", std::to_string(check), "--seed", seedArg});
    args.insert(args.end(), {"-o", staticIR});
    print("isakit-spec", args);
    if (kind == EmitKind::MLIR && !direct)
      print("isakit-opt",
            {staticIR, "--emit-bytecode", "-o", std::string(outputFilename)});
  }
  if (kind == EmitKind::C) {
    std::vector<std::string> args = {staticIR, "-o", cSource()};
    if (cPartCount() > 1)
      args.insert(args.end(), {"--parts", std::to_string(cPartCount())});
    if (cChecks)
      args.insert(args.end(),
                  {"--checks", std::to_string(cChecks), "--seed", seedArg});
    print("isakit-c", args);
    return;
  }
  if (kind == EmitKind::SMT) {
    std::vector<std::string> args = {staticIR};
    if (!smtRoot.empty())
      args.insert(args.end(), {"--root", smtRoot});
    if (smtSteps.getNumOccurrences())
      args.insert(args.end(), {"--steps", std::to_string(smtSteps)});
    if (flatMemory)
      args.push_back("--flat-memory");
    if (!smtPrefix.empty())
      args.insert(args.end(), {"--prefix", smtPrefix});
    args.insert(args.end(), {"-o", std::string(outputFilename)});
    print("isakit-smt", args);
    return;
  }
  if (kind != EmitKind::Lean)
    return;
  std::vector<std::string> args = {staticIR, "--namespace", ns};
  if (!leanState.empty())
    args.insert(args.end(), {"--state", leanState});
  if (leanTests)
    args.insert(args.end(),
                {"--tests", std::to_string(leanTests), "--seed", seedArg});
  args.insert(args.end(),
              {"-o", leanProject.empty() ? std::string(outputFilename)
                                         : leanProjectModel()});
  print("isakit-lean", args);
}

/// Returns whether a file holds a serialized Sail AST, whose header starts
/// with the string sail-ast.
static bool isSailFile(StringRef path) {
  ErrorOr<std::unique_ptr<MemoryBuffer>> buffer =
      MemoryBuffer::getFile(path, false, false);
  return buffer && (*buffer)->getBuffer().take_front(16).contains("sail-ast");
}

/// Returns whether a file holds a serialized ISA AST of iii, whose header is
/// an array that starts with the string iii-ast.
static bool isIntelFile(StringRef path) {
  ErrorOr<std::unique_ptr<MemoryBuffer>> buffer =
      MemoryBuffer::getFile(path, false, false);
  if (!buffer)
    return false;
  msgpack::Reader reader((*buffer)->getMemBufferRef());
  msgpack::Object object;
  Expected<bool> header = reader.read(object);
  if (!header || !*header || object.Kind != msgpack::Type::Array) {
    consumeError(header.takeError());
    return false;
  }
  Expected<bool> magic = reader.read(object);
  if (!magic || !*magic) {
    consumeError(magic.takeError());
    return false;
  }
  return object.Kind == msgpack::Type::String &&
         object.Raw == isakit::intel::serializationMagic;
}

/// Returns the directory of the runtime for the architecture of the
/// specification: RISC-V for a Sail specification, x86-64 for an ISA AST of
/// iii, and AArch64 otherwise.
static StringRef guestArch() {
  if (isSailFile(specFilename))
    return "riscv";
  if (isIntelFile(specFilename))
    return "x86_64";
  return "aarch64";
}

/// Imports an x86-64 specification serialized by iii. A function that cannot
/// be imported becomes a declaration, which is an error only when a root
/// reaches a call to it, so the diagnostics of the import are counted
/// rather than reported.
static mlir::OwningOpRef<mlir::ModuleOp>
loadIntelSpec(mlir::MLIRContext &context, const isakit::spec::Config *config) {
  Expected<std::unique_ptr<isakit::intel::Program>> program = [&] {
    StageTimer timer("read spec");
    return isakit::intel::readProgramFile(specFilename);
  }();
  if (!program) {
    error(toString(program.takeError()));
    return nullptr;
  }
  StageTimer timer("import");
  isakit::intel::ImportOptions options;
  if (config)
    for (const isakit::spec::Root &root : config->roots)
      if (root.encoding.empty())
        options.roots.push_back(root.function);
  isakit::intel::ImportResult result = [&] {
    mlir::ScopedDiagnosticHandler quiet(
        &context, [](mlir::Diagnostic &) { return mlir::success(); });
    return isakit::intel::importProgram(**program, context, options);
  }();
  if (result.failures)
    WithColor::warning(errs(), "isakit")
        << result.failures << " declarations could not be imported in full\n";
  if (failed(mlir::verify(*result.module)))
    return nullptr;
  return std::move(result.module);
}

/// Imports a Sail specification from the functions that the roots of the
/// configuration reach and the registers of the state that it declares and
/// pins, or every function without a configuration. A function that cannot be
/// imported becomes a declaration, which is an error only when a root reaches a
/// call to it.
static mlir::OwningOpRef<mlir::ModuleOp>
loadSailSpec(mlir::MLIRContext &context, const isakit::spec::Config *config) {
  Expected<std::unique_ptr<isakit::sail::Program>> program = [&] {
    StageTimer timer("read spec");
    return isakit::sail::readProgramFile(specFilename);
  }();
  if (!program) {
    error(toString(program.takeError()));
    return nullptr;
  }
  StageTimer timer("import");
  isakit::sail::ImportOptions options;
  if (config) {
    for (const isakit::spec::Root &root : config->roots)
      if (!llvm::is_contained(options.roots, root.function))
        options.roots.push_back(root.function);
    options.cuts = config->cuts;
    auto addRegister = [&](StringRef path) {
      options.registers.push_back(
          path.take_front(path.find_first_of(".[")).str());
    };
    if (!config->state.empty()) {
      llvm::for_each(config->state, addRegister);
      for (const auto &pin : config->pinned)
        addRegister(pin.first);
    }
    // Without roots, the replaced functions are imported for their
    // replacement.
    if (options.roots.empty())
      for (const auto &[from, to] : config->replaced)
        options.roots.insert(options.roots.end(), {from, to});
  }
  isakit::sail::ImportResult result =
      isakit::sail::importProgram(**program, context, options);
  if (result.failures)
    WithColor::warning(errs(), "isakit")
        << result.failures << " definitions could not be imported in full\n";
  if (failed(mlir::verify(*result.module)))
    return nullptr;
  return std::move(result.module);
}

/// Reads the specification as dynamic IR.
static mlir::OwningOpRef<mlir::ModuleOp>
loadSpec(mlir::MLIRContext &context, SourceMgr &sourceMgr,
         const isakit::spec::Config *config) {
  if (isMLIRFile(specFilename)) {
    mlir::OwningOpRef<mlir::ModuleOp> module =
        mlir::parseSourceFile<mlir::ModuleOp>(specFilename, sourceMgr,
                                              &context);
    if (!module)
      return nullptr;
    if (isakit::isa::getStage(*module) == isakit::isa::Stage::Static) {
      error(specFilename + " is static IR, pass it without --spec");
      return nullptr;
    }
    return module;
  }

  if (isSailFile(specFilename))
    return loadSailSpec(context, config);
  if (isIntelFile(specFilename))
    return loadIntelSpec(context, config);
  Expected<std::unique_ptr<isakit::asl::Program>> program = [&] {
    StageTimer timer("read spec");
    return isakit::asl::readProgramFile(specFilename);
  }();
  if (!program) {
    error(toString(program.takeError()));
    return nullptr;
  }
  StageTimer timer("import");
  isakit::asl::ImportOptions options;
  if (config)
    for (const isakit::spec::Root &root : config->roots)
      if (root.encoding.empty())
        options.roots.push_back(root.function);
  isakit::asl::ImportResult result =
      isakit::asl::importProgram(**program, context, options);
  if (result.failures) {
    error(Twine(result.failures) + " declarations could not be imported");
    return nullptr;
  }
  if (failed(mlir::verify(*result.module)))
    return nullptr;
  return std::move(result.module);
}

static bool writeModule(mlir::ModuleOp module, StringRef path, bool bytecode) {
  std::error_code ec;
  ToolOutputFile output(path, ec, sys::fs::OF_None);
  if (ec)
    return fail("cannot write " + path + ": " + ec.message());
  if (bytecode) {
    if (failed(mlir::writeBytecodeToFile(module, output.os())))
      return fail("cannot write " + path);
  } else {
    module.print(output.os());
  }
  output.keep();
  return true;
}

/// Writes the files of a Lake project around the model, with a copy of the
/// Isakit support library from the resource directory.
static bool writeLeanProject(StringRef resourceDir) {
  SmallString<256> source(resourceDir);
  sys::path::append(source, "lean");
  if (std::error_code ec = sys::fs::create_directories(leanProject))
    return fail("cannot create " + leanProject + ": " + ec.message());

  auto copy = [&](StringRef relative) {
    SmallString<256> from(source), to(leanProject);
    sys::path::append(from, relative);
    sys::path::append(to, relative);
    if (std::error_code ec =
            sys::fs::create_directories(sys::path::parent_path(to)))
      return fail("cannot create " + sys::path::parent_path(to) + ": " +
                  ec.message());
    if (std::error_code ec = sys::fs::copy_file(from, to))
      return fail("cannot copy " + from + " to " + to + ": " + ec.message());
    return true;
  };
  if (!copy("lean-toolchain") || !copy("Isakit.lean"))
    return false;
  SmallString<256> libDir(source);
  sys::path::append(libDir, "Isakit");
  std::error_code ec;
  for (sys::fs::recursive_directory_iterator it(libDir, ec), end;
       it != end && !ec; it.increment(ec)) {
    if (sys::path::extension(it->path()) != ".lean")
      continue;
    StringRef relative = StringRef(it->path()).drop_front(source.size() + 1);
    if (!copy(relative))
      return false;
  }
  if (ec)
    return fail("cannot read " + libDir + ": " + ec.message());

  SmallString<256> lakefile(leanProject);
  sys::path::append(lakefile, "lakefile.toml");
  ToolOutputFile output(lakefile, ec, sys::fs::OF_None);
  if (ec)
    return fail("cannot write " + lakefile + ": " + ec.message());
  output.os() << "name = \"" << ns << "\"\n"
              << "defaultTargets = [\"" << ns << "\"]\n\n"
              << "[[lean_lib]]\nname = \"Isakit\"\n\n"
              << "[[lean_lib]]\nname = \"" << ns << "\"\n";
  output.keep();
  return true;
}

/// Writes the files of a C model, with each further part of the source named
/// after the source with its number, or the single source of a model with an
/// inline header to standard output.
static bool writeCModel(const isakit::c::Files &files,
                        SmallVectorImpl<std::string> &sources) {
  auto write = [](StringRef path, StringRef text) {
    std::error_code ec;
    ToolOutputFile output(path, ec, sys::fs::OF_None);
    if (ec)
      return fail("cannot write " + path + ": " + ec.message());
    output.os() << text;
    output.keep();
    return true;
  };
  if (cSource() == "-")
    return write("-", files.sources.front());
  if (!write(cPath(".h"), files.header))
    return false;
  for (auto [i, text] : llvm::enumerate(files.sources)) {
    std::string path = i ? cPath("-" + std::to_string(i) + ".c") : cSource();
    if (!write(path, text))
      return false;
    sources.push_back(std::string(sys::path::filename(path)));
  }
  return files.checks.empty() || write(cPath("-checks.c"), files.checks);
}

/// Returns whether a file of the runtime directory belongs to the runtime of
/// the options. The user-mode runtime is its common part and the part of the
/// guest architecture, and the system-mode runtime its own two and the files
/// that it shares with the user-mode one. Both take the SoftFloat library for
/// the architectures whose floating-point cuts use it.
static bool inRuntime(StringRef file) {
  StringRef arch = guestArch();
  StringRef part = *sys::path::begin(file);
  if (part == "softfloat")
    return arch == "riscv" || arch == "x86_64";
  if (cRuntime == Runtime::System) {
    static const StringSet<> shared = {
        "aarch64/atomic.h", "riscv/float.c", "x86_64/cpuid.c",
        "x86_64/cpuid.h",   "x86_64/decode.c", "x86_64/decode.h",
        "x86_64/float.c",   "x86_64/x87.c"};
    return part == "system" || part == (arch + "-system").str() ||
           (part == arch && shared.contains(file));
  }
  return part == "common" || part == arch;
}

/// Writes a Makefile next to the C model, with a copy of the runtime from the
/// resource directory, that builds the model with the runtime and, with
/// checks, the program of the checks.
static bool writeCProject(StringRef resourceDir, ArrayRef<std::string> sources,
                          bool checks) {
  SmallString<256> source(resourceDir);
  sys::path::append(source, "runtime");
  std::vector<std::string> runtime;
  std::error_code ec;
  for (sys::fs::recursive_directory_iterator it(source, ec), end;
       it != end && !ec; it.increment(ec)) {
    StringRef ext = sys::path::extension(it->path());
    if (ext != ".c" && ext != ".h" && ext != ".txt")
      continue;
    StringRef relative = StringRef(it->path()).drop_front(source.size() + 1);
    if (!inRuntime(relative))
      continue;
    SmallString<256> to(cProject);
    sys::path::append(to, "runtime", relative);
    if (std::error_code e =
            sys::fs::create_directories(sys::path::parent_path(to)))
      return fail("cannot create " + sys::path::parent_path(to) + ": " +
                  e.message());
    if (std::error_code e = sys::fs::copy_file(it->path(), to))
      return fail("cannot copy " + it->path() + " to " + to + ": " +
                  e.message());
    if (ext == ".c")
      runtime.push_back(("runtime/" + relative).str());
  }
  if (ec)
    return fail("cannot read " + source + ": " + ec.message());
  llvm::sort(runtime);

  SmallString<256> makefile(cProject);
  sys::path::append(makefile, "Makefile");
  ToolOutputFile output(makefile, ec, sys::fs::OF_None);
  if (ec)
    return fail("cannot write " + makefile + ": " + ec.message());
  raw_ostream &os = output.os();
  bool system = cRuntime == Runtime::System;
  std::string program = system ? "isakit-system" : "isakit-user";
  os << "# Generated by isakit. Builds the model with the "
     << (system ? "system" : "user") << "-mode runtime.\n\n"
     << "CC = clang\n"
     << "# ThinLTO inlines the cuts of the runtime into the roots. Building "
        "with\n"
     << "# LTO= LDFLAGS= turns it off.\n"
     << "LTO = -flto=thin\n"
     << "CFLAGS = -std=c23 -O2 $(LTO)\n"
     << "LDFLAGS = -fuse-ld=lld\n"
     << "LDLIBS = -lm\n\n"
     << "MODEL = " << llvm::join(sources, " ") << "\n"
     << "RUNTIME = " << llvm::join(runtime, " ") << "\n\n"
     << "all: " << program << "\n\n"
     << "$(MODEL:.c=.o): %.o: %.c model.h\n"
     << "\t$(CC) $(CFLAGS) -c $< -o $@\n\n"
     << "$(RUNTIME:.c=.o): %.o: %.c model.h $(wildcard runtime/*/*.h "
        "runtime/*/*/*.h)\n"
     << "\t$(CC) $(CFLAGS) -I. -c $< -o $@\n\n"
     << program << ": $(MODEL:.c=.o) $(RUNTIME:.c=.o)\n"
     << "\t$(CC) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o $@\n\n";
  std::string clean = program;
  if (checks) {
    // The checks are one large file that gains nothing from LTO.
    os << "model-checks.o: model-checks.c model.h\n"
       << "\t$(CC) $(filter-out $(LTO),$(CFLAGS)) -c $< -o $@\n\n"
       << "model-checks: model-checks.o $(MODEL:.c=.o)\n"
       << "\t$(CC) $(CFLAGS) $(LDFLAGS) $^ -o $@\n\n"
       << "check: model-checks\n\t./model-checks\n\n";
    clean += " model-checks";
  }
  os << "clean:\n\trm -f " << clean << " *.o $(RUNTIME:.c=.o)\n\n"
     << ".PHONY: all" << (checks ? " check" : "") << " clean\n";
  output.keep();
  return true;
}

static int runSpec(mlir::ModuleOp module) {
  StageTimer timer("run");
  isakit::spec::EvaluatorOptions options;
  isakit::spec::EvaluationResult result =
      isakit::spec::evaluate(module, options, outs(), errs());
  outs().flush();
  switch (result.outcome) {
  case isakit::spec::Outcome::Exit:
    return static_cast<int>(result.status);
  case isakit::spec::Outcome::DynamicError:
    return 1;
  case isakit::spec::Outcome::InternalError:
  case isakit::spec::Outcome::Stopped:
    return 3;
  case isakit::spec::Outcome::ResourceError:
    return 4;
  }
  return 3;
}

/// Returns the option that gave the specification.
static std::string specFlag() { return target.empty() ? "--spec" : "--target"; }

/// Checks the combination of options and returns the backend to run.
static std::optional<EmitKind> validate() {
  if (inputFilename.empty() == specFilename.empty()) {
    error(inputFilename.empty()
              ? "no input, pass static IR, --spec, or --target"
              : "pass either static IR or " + specFlag() + ", not both");
    return std::nullopt;
  }
  if (!inputFilename.empty()) {
    if (inputFilename != "-" && !isMLIRFile(inputFilename)) {
      error(inputFilename + " is not static IR (.mlir, .mlirbc), pass a "
                            "specification with --spec");
      return std::nullopt;
    }
    for (auto [given, name] :
         {std::pair<bool, StringRef>{!configFilename.empty(), "--config"},
          {!selections.empty(), "--select"},
          {!programFilename.empty(), "--program"},
          {check != 0, "--check"},
          {run, "--run"},
          {noSimplify, "--no-simplify"}})
      if (given) {
        error(name + " requires --spec or --target");
        return std::nullopt;
      }
  }
  if (run) {
    if (!configFilename.empty() || !selections.empty() ||
        !programFilename.empty() || emit != EmitKind::Default ||
        !leanProject.empty() || !cProject.empty() || !smtRoot.empty() ||
        smtSteps.getNumOccurrences() || flatMemory || !smtPrefix.empty() ||
        outputFilename != "-") {
      error("--run takes no --config, --select, --program, --emit, "
            "--lean-project, --c-project, --root, --steps, --flat-memory, "
            "--smt-prefix, or -o");
      return std::nullopt;
    }
    return EmitKind::Default;
  }
  if (!specFilename.empty() && configFilename.empty() && selections.empty() &&
      programFilename.empty() && !hasInstructions()) {
    error(specFlag() + " requires --config, --select, --program, --inst, or "
                       "--asm");
    return std::nullopt;
  }
  if (!programSymbols.empty() && programFilename.empty()) {
    error("--symbol requires --program");
    return std::nullopt;
  }
  if (!programFilename.empty()) {
    if (!cProject.empty() ||
        (emit != EmitKind::Default && emit != EmitKind::Lean &&
         emit != EmitKind::SMT)) {
      error("--program requires the Lean or SMT backend");
      return std::nullopt;
    }
    if (printCommands) {
      error("-### does not support --program");
      return std::nullopt;
    }
  }
  EmitKind kind = emit;
  if (!leanProject.empty() && !cProject.empty()) {
    error("pass either --lean-project or --c-project, not both");
    return std::nullopt;
  }
  if (cRuntime.getNumOccurrences() && cProject.empty()) {
    error("--c-runtime requires --c-project");
    return std::nullopt;
  }
  if (!cProject.empty()) {
    if ((kind != EmitKind::Default && kind != EmitKind::C) ||
        outputFilename != "-") {
      error("--c-project writes a C model and takes no -o");
      return std::nullopt;
    }
    if (printCommands) {
      error("-### does not support --c-project");
      return std::nullopt;
    }
    if (!smtRoot.empty()) {
      error("--root selects the root of an SMT-LIB relation");
      return std::nullopt;
    }
    if (smtSteps.getNumOccurrences() || flatMemory || !smtPrefix.empty()) {
      error("--steps, --flat-memory, and --smt-prefix require the SMT backend");
      return std::nullopt;
    }
    return EmitKind::C;
  }
  if (!leanProject.empty()) {
    if ((kind != EmitKind::Default && kind != EmitKind::Lean) ||
        outputFilename != "-") {
      error("--lean-project writes a Lean model and takes no -o");
      return std::nullopt;
    }
    if (!isLeanModuleName(ns) || ns == "Isakit") {
      error("--lean-project requires --namespace to be an identifier other "
            "than Isakit");
      return std::nullopt;
    }
    if (printCommands) {
      error("-### does not support --lean-project");
      return std::nullopt;
    }
    if (cChecks || cParts.getNumOccurrences()) {
      error("--c-parts and --c-checks require the C backend");
      return std::nullopt;
    }
    if (!leanState.empty()) {
      error("--lean-project writes the state into the model and takes no "
            "--lean-state");
      return std::nullopt;
    }
    if (!smtRoot.empty()) {
      error("--root selects the root of an SMT-LIB relation");
      return std::nullopt;
    }
    if (smtSteps.getNumOccurrences() || flatMemory || !smtPrefix.empty()) {
      error("--steps, --flat-memory, and --smt-prefix require the SMT backend");
      return std::nullopt;
    }
    return EmitKind::Lean;
  }
  if (kind == EmitKind::Default) {
    kind = isMLIRFile(outputFilename)  ? EmitKind::MLIR
           : isSMTFile(outputFilename) ? EmitKind::SMT
           : isCFile(outputFilename)   ? EmitKind::C
                                       : EmitKind::Lean;
  }
  if (!programFilename.empty() && kind != EmitKind::Lean &&
      kind != EmitKind::SMT) {
    error("--program requires the Lean or SMT backend");
    return std::nullopt;
  }
  if (kind == EmitKind::C && outputFilename != "-" &&
      !isCFile(outputFilename)) {
    error("the C backend requires -o with a .c file, or writes to standard "
          "output");
    return std::nullopt;
  }
  if (kind == EmitKind::C && outputFilename == "-" &&
      (cChecks || cParts > 1)) {
    error("the C backend writes one file to standard output, without "
          "--c-parts or --c-checks");
    return std::nullopt;
  }
  if ((cChecks || cParts.getNumOccurrences()) && kind != EmitKind::C) {
    error("--c-parts and --c-checks require the C backend");
    return std::nullopt;
  }
  if (!smtRoot.empty() && kind != EmitKind::SMT) {
    error("--root selects the root of an SMT-LIB relation");
    return std::nullopt;
  }
  if ((smtSteps.getNumOccurrences() || flatMemory || !smtPrefix.empty()) &&
      kind != EmitKind::SMT) {
    error("--steps, --flat-memory, and --smt-prefix require the SMT backend");
    return std::nullopt;
  }
  if (!leanState.empty() && kind != EmitKind::Lean) {
    error("--lean-state requires the Lean backend");
    return std::nullopt;
  }
  if (!leanState.empty() &&
      !llvm::all_of(llvm::split(leanState, '.'), isLeanModuleName)) {
    error("--lean-state requires the name of a Lean module");
    return std::nullopt;
  }
  if (kind == EmitKind::LeanState && printCommands) {
    error("-### does not support --emit=lean-state");
    return std::nullopt;
  }
  if (kind == EmitKind::LeanState &&
      (!selections.empty() || hasInstructions() || leanTests)) {
    error("--emit=lean-state takes no --select, --inst, --asm, or "
          "--lean-tests");
    return std::nullopt;
  }
  if (kind == EmitKind::MLIR && !inputFilename.empty()) {
    error("the input is already static IR");
    return std::nullopt;
  }
  return kind;
}

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  cl::HideUnrelatedOptions(category);
  cl::SetVersionPrinter([](raw_ostream &os) { isakit::printVersion(os); });
  cl::ParseCommandLineOptions(argc, argv, "isakit\n");

  std::string executable =
      sys::fs::getMainExecutable(argv[0], reinterpret_cast<void *>(&main));
  std::string resourceDir = getResourceDir(executable);
  std::string sysroot = getSysroot(resourceDir);
  if (printResourceDir || printSysroot) {
    outs() << (printResourceDir ? resourceDir : sysroot) << "\n";
    return 0;
  }

  std::optional<TargetFiles> targetFiles;
  if (!target.empty()) {
    if (!specFilename.empty())
      return error("pass either --spec or --target, not both");
    targetFiles = findTarget(sysroot);
    if (!targetFiles) {
      // An installation with frontends generates the AArch64 and x86-64
      // specifications with isakit-sysroot.
      StringRef arch = StringRef(target).split('-').first;
      SmallString<256> frontend(resourceDir);
      sys::path::append(frontend, "frontend");
      if ((arch == "aarch64" || arch == "x86_64") &&
          sys::fs::is_directory(frontend))
        WithColor::note(errs(), "isakit")
            << "run isakit-sysroot " << arch
            << " to generate the specification from the vendor release\n";
      return 1;
    }
    if (encodingsFilename.empty())
      encodingsFilename = targetFiles->tree;
    if (encodingsOf.empty() && !listRoots)
      specFilename = targetFiles->spec;
  }

  if (!encodingsOf.empty() && listRoots)
    return error("pass either --encodings-of or --list, not both");
  if (!encodingsOf.empty())
    return printEncodings();
  if (hasInstructions()) {
    if (target.empty())
      return error("--inst and --asm require --target");
    if (!inputFilename.empty() || !selections.empty() ||
        !programFilename.empty() || run || printCommands)
      return error("--inst and --asm take no input, --select, --program, "
                   "--run, or -###");
    SmallString<256> path(sysroot);
    sys::path::append(path, StringRef(target).split('-').first, "configs",
                      "linux-user.yaml");
    if (configFilename.empty() && sys::fs::exists(path))
      configFilename = std::string(path);
  }
  if (listRoots)
    return printList();

  std::optional<EmitKind> kind = validate();
  if (!kind)
    return 1;
  if (saveTemps.getNumOccurrences() && saveTemps.empty())
    saveTemps = ".";

  std::optional<isakit::spec::Config> config;
  if (!configFilename.empty()) {
    Expected<isakit::spec::Config> read =
        isakit::spec::readConfig(configFilename);
    if (!read)
      return error(toString(read.takeError()));
    config = std::move(*read);
  } else if (!selections.empty() || !programFilename.empty() ||
             hasInstructions()) {
    config.emplace();
  }
  if (config)
    addSelections(*config);
  std::vector<isakit::lean::Instruction> instructions;
  if (!programFilename.empty() && !addProgram(*config, instructions))
    return 1;
  if (hasInstructions() && !addInstructions(*config))
    return 1;
  // The state that a configuration declares does not depend on its roots.
  if (*kind == EmitKind::LeanState && config) {
    config->selections.clear();
    config->roots.clear();
  }
  bool needsTree = config && isakit::spec::needsEncodings(*config);
  if (needsTree && encodingsFilename.empty()) {
    if (targetFiles)
      return error("the configuration needs an encoding tree, which the "
                   "target " +
                   targetFiles->name + " does not have");
    return error("the configuration needs an encoding tree, given with "
                 "--encodings");
  }

  if (printCommands) {
    printToolCommands(sys::path::parent_path(executable), *kind, needsTree);
    return 0;
  }

  if (needsTree) {
    if (!sys::fs::exists(encodingsFilename))
      return error("the encoding tree " + encodingsFilename +
                   " does not exist");
    if (Error e = isakit::spec::expandRoots(*config, encodingsFilename))
      return error(toString(std::move(e)));
  }

  if (verbose) {
    isakit::printVersion(errs());
    errs() << "resource dir: " << resourceDir << "\n";
    errs() << "sysroot: " << sysroot << "\n";
    if (targetFiles)
      errs() << "target: " << targetFiles->name << "\n";
  }

  if (!saveTemps.empty())
    if (std::error_code ec = sys::fs::create_directories(saveTemps))
      return error("cannot create " + saveTemps + ": " + ec.message());

  mlir::MLIRContext context;
  context.loadDialect<mlir::arith::ArithDialect, mlir::cf::ControlFlowDialect,
                      mlir::func::FuncDialect, mlir::scf::SCFDialect,
                      mlir::ub::UBDialect, circt::comb::CombDialect,
                      circt::hw::HWDialect, isakit::ap::APDialect,
                      isakit::isa::ISADialect, isakit::var::VarDialect>();
  SourceMgr sourceMgr;
  mlir::SourceMgrDiagnosticHandler diagnostics(sourceMgr, &context);

  mlir::OwningOpRef<mlir::ModuleOp> staticModule;
  if (!specFilename.empty()) {
    mlir::OwningOpRef<mlir::ModuleOp> module =
        loadSpec(context, sourceMgr, config ? &*config : nullptr);
    if (!module)
      return run ? 3 : 1;
    if (!saveTemps.empty() && !isMLIRFile(specFilename) &&
        !writeModule(*module, tempPath(".dynamic.mlirbc"), true))
      return 1;
    if (run)
      return runSpec(*module);

    {
      StageTimer timer("specialize");
      if (failed(isakit::spec::prepareModule(*module, *config)))
        return 1;
      isakit::spec::EvaluatorOptions options;
      staticModule =
          isakit::spec::specialize(*module, *config, options, errs());
      if (!staticModule)
        return 1;
    }
    if (!noSimplify) {
      StageTimer timer("simplify");
      if (failed(isakit::spec::simplify(*staticModule)))
        return 1;
    }
    if (!saveTemps.empty() &&
        !writeModule(*staticModule, tempPath(".static.mlir"), false))
      return 1;
    if (check) {
      StageTimer timer("check");
      if (failed(isakit::spec::checkSpecialization(
              *module, *staticModule, *config, check, seed, errs())))
        return 2;
    }
  } else {
    staticModule = mlir::parseSourceFile<mlir::ModuleOp>(inputFilename,
                                                         sourceMgr, &context);
    if (!staticModule)
      return 1;
    if (isakit::isa::getStage(*staticModule) == isakit::isa::Stage::Dynamic)
      return error(inputFilename + " is dynamic IR, pass it with --spec");
  }

  if (*kind == EmitKind::MLIR)
    return writeModule(*staticModule, outputFilename,
                       isBytecodeFile(outputFilename))
               ? 0
               : 1;

  if (*kind == EmitKind::SMT) {
    for (const isakit::lean::Instruction &inst : instructions)
      if (inst.relocation)
        return error("the program refers to " + inst.relocation->symbol +
                     " at offset 0x" + utohexstr(inst.offset, true) +
                     ", pass a linked file");
    StageTimer timer("emit smt");
    isakit::smtlib::EmitOptions options;
    options.root = smtRoot;
    options.steps = smtSteps;
    options.flatMemory = flatMemory;
    options.prefix = smtPrefix;
    if (!programFilename.empty()) {
      options.symbols.assign(programSymbols.begin(), programSymbols.end());
      options.instructions = std::move(instructions);
    }
    std::string relation;
    llvm::raw_string_ostream os(relation);
    if (failed(isakit::smtlib::emit(*staticModule, options, os, errs())))
      return 1;
    std::error_code ec;
    ToolOutputFile output(outputFilename, ec, sys::fs::OF_None);
    if (ec)
      return error("cannot write " + outputFilename + ": " + ec.message());
    output.os() << relation;
    output.keep();
    return 0;
  }

  if (*kind == EmitKind::C) {
    StageTimer timer("emit c");
    isakit::c::EmitOptions options;
    options.header = std::string(sys::path::filename(cPath(".h")));
    options.inlineHeader = cSource() == "-";
    options.parts = cPartCount();
    options.checks = cChecks;
    options.seed = seed;
    isakit::c::Files files;
    if (failed(isakit::c::emit(*staticModule, options, files, errs())))
      return 1;
    if (!cProject.empty())
      if (std::error_code ec = sys::fs::create_directories(cProject))
        return error("cannot create " + cProject + ": " + ec.message());
    SmallVector<std::string> sources;
    if (!writeCModel(files, sources))
      return 1;
    if (!cProject.empty() && !writeCProject(resourceDir, sources, cChecks))
      return 1;
    return 0;
  }

  StageTimer timer("emit lean");
  mlir::OwningOpRef<mlir::ModuleOp> prepared(staticModule->clone());
  if (failed(isakit::model::prepare(*prepared, "Lean")))
    return 1;
  isakit::lean::EmitOptions options;
  options.ns = ns;
  options.state = leanState;
  options.tests = leanTests;
  options.seed = seed;
  if (!programFilename.empty()) {
    options.symbols.assign(programSymbols.begin(), programSymbols.end());
    options.instructions = std::move(instructions);
  }
  std::string model;
  llvm::raw_string_ostream os(model);
  if (failed(*kind == EmitKind::LeanState
                 ? isakit::lean::emitState(*prepared, options, os, errs())
                 : isakit::lean::emit(*prepared, *staticModule, options, os,
                                      errs())))
    return 1;
  if (!leanProject.empty() && !writeLeanProject(resourceDir))
    return 1;
  std::string path =
      leanProject.empty() ? std::string(outputFilename) : leanProjectModel();
  std::error_code ec;
  ToolOutputFile output(path, ec, sys::fs::OF_None);
  if (ec)
    return error("cannot write " + path + ": " + ec.message());
  output.os() << model;
  output.keep();
  return 0;
}
