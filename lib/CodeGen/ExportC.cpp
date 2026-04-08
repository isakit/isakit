//===- ExportC.cpp - Export ASL IR to C code ------------------------------===//
//
// This file implements C code emission from the ASL MLIR dialect.
//
//===----------------------------------------------------------------------===//

#include "aslkit/CodeGen/ExportC.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Operation.h"
#include "mlir/Pass/Pass.h"
#include "mlir/Support/LogicalResult.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/ADT/TypeSwitch.h"
#include "llvm/Support/raw_ostream.h"

using namespace mlir;
using namespace aslkit::asl;

//===----------------------------------------------------------------------===//
// CEmitter
//===----------------------------------------------------------------------===//

namespace {

/// Main emitter class. Walks the ASL IR and produces C code.
class CEmitter {
public:
  explicit CEmitter(llvm::raw_ostream &os) : os(os) {}

  /// Emit a complete C header with type declarations and function prototypes.
  /// If \p pragmaOnce is true, emit `#pragma once` (for standalone headers).
  LogicalResult emitHeader(ModuleOp module, bool pragmaOnce = false);

  /// Emit function definitions for all functions in the module.
  LogicalResult emitDefinitions(ModuleOp module);

  /// Emit function definitions for a subset of functions (for split output).
  LogicalResult emitDefinitions(ModuleOp module, unsigned splitIndex,
                                unsigned splitCount);

  /// Emit a single operation, dispatching to per-op methods.
  LogicalResult emitOperation(Operation *op);

  //===--------------------------------------------------------------------===//
  // Per-op emission
  //===--------------------------------------------------------------------===//

  LogicalResult emitOp(IntConstantOp op);
  LogicalResult emitOp(BitsConstantOp op);
  LogicalResult emitOp(AddBitsOp op);
  LogicalResult emitOp(AddBitsIntOp op);
  LogicalResult emitOp(AddIntOp op);
  LogicalResult emitOp(SubIntOp op);
  LogicalResult emitOp(EqIntOp op);
  LogicalResult emitOp(LeIntOp op);
  LogicalResult emitOp(ExpIntOp op);
  LogicalResult emitOp(NeIntOp op);
  LogicalResult emitOp(EqBitsOp op);
  LogicalResult emitOp(AssertOp op);
  LogicalResult emitOp(NotBitsOp op);
  LogicalResult emitOp(CvtBitsUIntOp op);
  LogicalResult emitOp(CvtBitsSIntOp op);
  LogicalResult emitOp(CvtIntBitsOp op);
  LogicalResult emitOp(ZeroExtendOp op);
  LogicalResult emitOp(SignExtendOp op);
  LogicalResult emitOp(TruncateOp op);
  LogicalResult emitOp(ReplicateOp op);
  LogicalResult emitOp(LSLOp op);
  LogicalResult emitOp(LSROp op);
  LogicalResult emitOp(ASROp op);
  LogicalResult emitOp(ROROp op);
  LogicalResult emitOp(SliceWidthOp op);
  LogicalResult emitOp(ConcatOp op);
  LogicalResult emitOp(ArrayGetOp op);
  LogicalResult emitOp(ArraySetOp op);
  LogicalResult emitOp(ReadGlobalOp op);
  LogicalResult emitOp(WriteGlobalOp op);
  LogicalResult emitOp(func::CallOp op);
  LogicalResult emitOp(UnreachableOp op);
  LogicalResult emitOp(ArbitraryOp op);
  LogicalResult emitOp(cf::BranchOp op);
  LogicalResult emitOp(cf::CondBranchOp op);
  LogicalResult emitOp(cf::SwitchOp op);
  LogicalResult emitOp(scf::IfOp op);
  LogicalResult emitOp(scf::WhileOp op);
  LogicalResult emitOp(scf::ConditionOp op);
  LogicalResult emitOp(scf::YieldOp op);
  LogicalResult emitOp(scf::IndexSwitchOp op);
  LogicalResult emitOp(ub::PoisonOp op);
  LogicalResult emitOp(arith::ConstantOp op);
  LogicalResult emitOp(arith::XOrIOp op);
  LogicalResult emitOp(arith::ExtUIOp op);
  LogicalResult emitOp(arith::IndexCastUIOp op);
  LogicalResult emitOp(arith::SelectOp op);
  LogicalResult emitOp(func::FuncOp op);
  LogicalResult emitOp(func::ReturnOp op);

  /// Emit all operations in a block.
  LogicalResult emitBlock(Block &block);

  /// Emit a C type name for an ASL IR type.
  LogicalResult emitType(Type type);

  /// Return the C type name as a string, or empty on failure.
  std::string getTypeName(Type type);

private:
  llvm::raw_ostream &os;

  /// Current indentation level.
  unsigned indentLevel = 0;

  /// Counter for generating unique temporary variable names.
  unsigned nextTempId = 0;

  /// Map from SSA values to their C variable names.
  llvm::DenseMap<Value, std::string> valueNames;

  /// Map from blocks to their C label names.
  llvm::DenseMap<Block *, std::string> blockNames;

  /// Counter for generating unique block label names.
  unsigned nextBlockId = 0;

  /// Set of array types we've emitted typedefs for.
  llvm::StringSet<> declaredArrayTypes;

  /// Generate a fresh temporary name.
  std::string freshName() { return "v" + std::to_string(nextTempId++); }

  /// Get or assign a name for an SSA value.
  std::string getName(Value val);

  /// Assign a specific name to an SSA value.
  void setName(Value val, const std::string &name);

  /// Check if an op's result should be inlined at use sites rather than
  /// emitted as a separate variable declaration.
  static bool shouldInline(Operation *op);

  /// Emit a result as either an inline expression or a variable declaration.
  /// If the result has a single use and the op is pure, the expression string
  /// is stored for inline emission at the use site. Otherwise a variable
  /// declaration is emitted.
  LogicalResult emitResult(Value result, const std::string &expr);

  /// Sanitize a symbol name for valid C identifier.
  static std::string sanitizeName(llvm::StringRef name);

  /// Get or assign a label name for a block.
  std::string getBlockName(Block *block);

  /// Emit assignments to block argument variables, then a goto.
  LogicalResult emitBranchTo(Block *dest, OperandRange args);

  /// Get the C typedef name for an array type, e.g. "asl_array_31_uint64_t".
  std::string getArrayTypeName(ArrayType type);

  /// Emit a typedef for an array type if not already emitted.
  LogicalResult emitArrayTypedef(ArrayType type);

  /// Emit current indentation.
  void indent();

  /// RAII helper for indentation.
  struct IndentScope {
    CEmitter &emitter;
    IndentScope(CEmitter &e) : emitter(e) { ++emitter.indentLevel; }
    ~IndentScope() { --emitter.indentLevel; }
  };
};

} // namespace

//===----------------------------------------------------------------------===//
// Helpers
//===----------------------------------------------------------------------===//

std::string CEmitter::getName(Value val) {
  auto it = valueNames.find(val);
  if (it != valueNames.end())
    return it->second;
  std::string name = freshName();
  valueNames[val] = name;
  return name;
}

void CEmitter::setName(Value val, const std::string &name) {
  valueNames[val] = name;
}

bool CEmitter::shouldInline(Operation *op) {
  if (op->getNumResults() != 1)
    return false;
  // Never inline ops whose expressions aren't valid in arbitrary contexts.
  if (isa<ArbitraryOp, ub::PoisonOp>(op))
    return false;
  Value result = op->getResult(0);
  // Constants are always inlined (free to duplicate).
  if (op->hasTrait<OpTrait::ConstantLike>() ||
      isa<arith::ConstantOp, IntConstantOp, BitsConstantOp, EnumConstantOp>(op))
    return true;
  // Single-use pure ops are inlined.
  if (result.hasOneUse() && isPure(op))
    return true;
  return false;
}

LogicalResult CEmitter::emitResult(Value result, const std::string &expr) {
  if (shouldInline(result.getDefiningOp())) {
    setName(result, "(" + expr + ")");
    return success();
  }
  std::string name = freshName();
  indent();
  if (failed(emitType(result.getType())))
    return result.getDefiningOp()->emitError("unsupported result type");
  os << " " << name << " = " << expr << ";\n";
  setName(result, name);
  return success();
}

std::string CEmitter::sanitizeName(llvm::StringRef name) {
  std::string result;
  result.reserve(name.size());
  for (char c : name) {
    result.push_back(llvm::isAlnum(c) || c == '_' ? c : '_');
  }
  return result;
}

std::string CEmitter::getBlockName(Block *block) {
  auto it = blockNames.find(block);
  if (it != blockNames.end())
    return it->second;
  std::string name = "bb" + std::to_string(nextBlockId++);
  blockNames[block] = name;
  return name;
}

LogicalResult CEmitter::emitBranchTo(Block *dest, OperandRange args) {
  std::string label = getBlockName(dest);
  // Assign block argument variables before the goto.
  for (auto [arg, val] : llvm::zip(dest->getArguments(), args)) {
    indent();
    os << getName(arg) << " = " << getName(val) << ";\n";
  }
  indent();
  os << "goto " << label << ";\n";
  return success();
}

std::string CEmitter::getArrayTypeName(ArrayType type) {
  std::string elemName;
  llvm::raw_string_ostream elemOs(elemName);
  // Build a name like "asl_array_31_uint64" from the element type.
  if (isa<BitsType>(type.getElementType()))
    elemOs << "uint64";
  else if (isa<IntType>(type.getElementType()))
    elemOs << "int64";
  else if (auto intTy = dyn_cast<IntegerType>(type.getElementType());
           intTy && intTy.getWidth() == 1)
    elemOs << "bool";
  else
    elemOs << "unsupported";
  return "asl_array_" + std::to_string(type.getSize()) + "_" + elemName + "_t";
}

LogicalResult CEmitter::emitArrayTypedef(ArrayType type) {
  std::string typeName = getArrayTypeName(type);
  if (!declaredArrayTypes.insert(typeName).second)
    return success();
  os << "typedef struct { ";
  if (failed(emitType(type.getElementType())))
    return failure();
  os << " data[" << type.getSize() << "]; } " << typeName << ";\n";
  return success();
}

void CEmitter::indent() {
  for (unsigned i = 0; i < indentLevel; ++i)
    os << "  ";
}

//===----------------------------------------------------------------------===//
// Operation dispatch
//===----------------------------------------------------------------------===//

LogicalResult CEmitter::emitOperation(Operation *op) {
  return llvm::TypeSwitch<Operation *, LogicalResult>(op)
      .Case<IntConstantOp, BitsConstantOp, AddBitsOp, AddBitsIntOp, AddIntOp,
            SubIntOp, EqIntOp, LeIntOp, ExpIntOp, NeIntOp, EqBitsOp,
            AssertOp,
            NotBitsOp, CvtBitsUIntOp, CvtBitsSIntOp, CvtIntBitsOp,
            ZeroExtendOp, SignExtendOp, TruncateOp, ReplicateOp,
            LSLOp, LSROp, ASROp, ROROp,
            SliceWidthOp, ConcatOp, ArrayGetOp,
            ArraySetOp, ReadGlobalOp, WriteGlobalOp, func::CallOp,
            UnreachableOp, ArbitraryOp, cf::BranchOp, cf::CondBranchOp,
            cf::SwitchOp, scf::IfOp, scf::WhileOp, scf::ConditionOp,
            scf::YieldOp, scf::IndexSwitchOp, ub::PoisonOp, arith::ConstantOp,
            arith::XOrIOp,
            arith::ExtUIOp, arith::IndexCastUIOp, arith::SelectOp, func::FuncOp,
            func::ReturnOp>(
          [&](auto op) { return emitOp(op); })
      .Default([&](Operation *op) {
        return op->emitError("unsupported op for C emission: ")
               << op->getName();
      });
}

//===----------------------------------------------------------------------===//
// Per-op emission
//===----------------------------------------------------------------------===//

LogicalResult CEmitter::emitOp(IntConstantOp op) {
  APInt val = op.getValue();
  if (!val.isSignedIntN(64))
    return op.emitError("integer constant does not fit in int64_t");
  return emitResult(op.getResult(),
                    std::to_string(val.getSExtValue()) + "LL");
}

LogicalResult CEmitter::emitOp(BitsConstantOp op) {
  auto bitsType = cast<BitsType>(op.getResult().getType());
  unsigned width = bitsType.getWidth();
  if (width > 64)
    return op.emitError("bitvector constant wider than 64 bits");
  return emitResult(op.getResult(),
                    "UINT64_C(0x" +
                        llvm::utohexstr(op.getValue().getZExtValue()) + ")");
}

LogicalResult CEmitter::emitOp(AddBitsOp op) {
  unsigned w = cast<BitsType>(op.getResult().getType()).getWidth();
  return emitResult(op.getResult(), "bv_add(" + getName(op.getLhs()) + ", " +
                                        getName(op.getRhs()) + ", " +
                                        std::to_string(w) + ")");
}

LogicalResult CEmitter::emitOp(AddBitsIntOp op) {
  unsigned w = cast<BitsType>(op.getResult().getType()).getWidth();
  return emitResult(op.getResult(),
                    "bv_add(" + getName(op.getBv()) + ", (uint64_t)" +
                        getName(op.getInteger()) + ", " + std::to_string(w) +
                        ")");
}

LogicalResult CEmitter::emitOp(AddIntOp op) {
  return emitResult(op.getResult(),
                    getName(op.getLhs()) + " + " + getName(op.getRhs()));
}

LogicalResult CEmitter::emitOp(SubIntOp op) {
  return emitResult(op.getResult(),
                    getName(op.getLhs()) + " - " + getName(op.getRhs()));
}

LogicalResult CEmitter::emitOp(EqIntOp op) {
  return emitResult(op.getResult(),
                    getName(op.getLhs()) + " == " + getName(op.getRhs()));
}

LogicalResult CEmitter::emitOp(ExpIntOp op) {
  return emitResult(op.getResult(), "asl_exp_int(" + getName(op.getLhs()) +
                                        ", " + getName(op.getRhs()) + ")");
}

LogicalResult CEmitter::emitOp(LeIntOp op) {
  return emitResult(op.getResult(),
                    getName(op.getLhs()) + " <= " + getName(op.getRhs()));
}

LogicalResult CEmitter::emitOp(NeIntOp op) {
  return emitResult(op.getResult(),
                    getName(op.getLhs()) + " != " + getName(op.getRhs()));
}

LogicalResult CEmitter::emitOp(EqBitsOp op) {
  return emitResult(op.getResult(),
                    getName(op.getLhs()) + " == " + getName(op.getRhs()));
}

LogicalResult CEmitter::emitOp(AssertOp op) {
  indent();
  os << "asl_assert(" << getName(op.getCondition()) << ", \""
     << op.getMessage().str() << "\");\n";
  return success();
}

LogicalResult CEmitter::emitOp(NotBitsOp op) {
  unsigned w = cast<BitsType>(op.getResult().getType()).getWidth();
  return emitResult(op.getResult(), "bv_not(" + getName(op.getInput()) + ", " +
                                        std::to_string(w) + ")");
}

LogicalResult CEmitter::emitOp(CvtBitsUIntOp op) {
  return emitResult(op.getResult(),
                    "(int64_t)" + getName(op.getInput()));
}

LogicalResult CEmitter::emitOp(CvtBitsSIntOp op) {
  unsigned w = cast<BitsType>(op.getInput().getType()).getWidth();
  return emitResult(op.getResult(),
                    "bv_to_s64(" + getName(op.getInput()) + ", " +
                        std::to_string(w) + ")");
}

LogicalResult CEmitter::emitOp(CvtIntBitsOp op) {
  unsigned w = cast<BitsType>(op.getResult().getType()).getWidth();
  return emitResult(op.getResult(), "(uint64_t)" + getName(op.getInput()) +
                                        " & BV_MASK(" + std::to_string(w) +
                                        ")");
}

LogicalResult CEmitter::emitOp(ZeroExtendOp op) {
  unsigned newW = cast<BitsType>(op.getResult().getType()).getWidth();
  return emitResult(op.getResult(),
                    getName(op.getInput()) + " & BV_MASK(" +
                        std::to_string(newW) + ")");
}

LogicalResult CEmitter::emitOp(SignExtendOp op) {
  unsigned oldW = cast<BitsType>(op.getInput().getType()).getWidth();
  unsigned newW = cast<BitsType>(op.getResult().getType()).getWidth();
  return emitResult(op.getResult(),
                    "asl_SignExtend(" + getName(op.getInput()) + ", " +
                        std::to_string(oldW) + ", " + std::to_string(newW) +
                        ")");
}

LogicalResult CEmitter::emitOp(TruncateOp op) {
  unsigned w = cast<BitsType>(op.getResult().getType()).getWidth();
  return emitResult(op.getResult(),
                    getName(op.getInput()) + " & BV_MASK(" +
                        std::to_string(w) + ")");
}

LogicalResult CEmitter::emitOp(ReplicateOp op) {
  unsigned srcW = cast<BitsType>(op.getInput().getType()).getWidth();
  unsigned dstW = cast<BitsType>(op.getResult().getType()).getWidth();
  return emitResult(op.getResult(),
                    "asl_Replicate(" + getName(op.getInput()) + ", " +
                        std::to_string(srcW) + ", " + std::to_string(dstW) +
                        ")");
}

LogicalResult CEmitter::emitOp(LSLOp op) {
  unsigned w = cast<BitsType>(op.getResult().getType()).getWidth();
  return emitResult(op.getResult(),
                    "asl_LSL(" + getName(op.getInput()) + ", " +
                        std::to_string(w) + ", " + getName(op.getShift()) +
                        ")");
}

LogicalResult CEmitter::emitOp(LSROp op) {
  unsigned w = cast<BitsType>(op.getResult().getType()).getWidth();
  return emitResult(op.getResult(),
                    "asl_LSR(" + getName(op.getInput()) + ", " +
                        std::to_string(w) + ", " + getName(op.getShift()) +
                        ")");
}

LogicalResult CEmitter::emitOp(ASROp op) {
  unsigned w = cast<BitsType>(op.getResult().getType()).getWidth();
  return emitResult(op.getResult(),
                    "asl_ASR(" + getName(op.getInput()) + ", " +
                        std::to_string(w) + ", " + getName(op.getShift()) +
                        ")");
}

LogicalResult CEmitter::emitOp(ROROp op) {
  unsigned w = cast<BitsType>(op.getResult().getType()).getWidth();
  return emitResult(op.getResult(),
                    "asl_ROR(" + getName(op.getInput()) + ", " +
                        std::to_string(w) + ", " + getName(op.getShift()) +
                        ")");
}

LogicalResult CEmitter::emitOp(SliceWidthOp op) {
  return emitResult(op.getResult(),
                    "bv_slice_width(" + getName(op.getInput()) + ", " +
                        getName(op.getLo()) + ", " + getName(op.getWidth()) +
                        ")");
}

LogicalResult CEmitter::emitOp(ReadGlobalOp op) {
  return emitResult(op.getResult(), op.getGlobalName().str());
}

LogicalResult CEmitter::emitOp(WriteGlobalOp op) {
  indent();
  os << op.getGlobalName() << " = " << getName(op.getValue()) << ";\n";
  return success();
}

LogicalResult CEmitter::emitOp(func::CallOp op) {
  unsigned numResults = op.getNumResults();
  if (numResults > 1)
    return op.emitError("multi-return calls not yet supported");

  std::string callExpr = sanitizeName(op.getCallee()) + "(";
  for (unsigned i = 0; i < op.getNumOperands(); ++i) {
    if (i > 0)
      callExpr += ", ";
    callExpr += getName(op.getOperand(i));
  }
  callExpr += ")";

  if (numResults == 1) {
    // Calls have side effects, so never inline — always emit as a variable.
    std::string name = freshName();
    indent();
    if (failed(emitType(op.getResult(0).getType())))
      return op.emitError("unsupported call result type");
    os << " " << name << " = " << callExpr << ";\n";
    setName(op.getResult(0), name);
  } else {
    indent();
    os << callExpr << ";\n";
  }
  return success();
}

LogicalResult CEmitter::emitOp(UnreachableOp op) {
  indent();
  os << "__builtin_unreachable();\n";
  return success();
}

LogicalResult CEmitter::emitOp(ArbitraryOp op) {
  return emitResult(op.getResult(), "{0}");
}

LogicalResult CEmitter::emitOp(cf::BranchOp op) {
  return emitBranchTo(op.getDest(), op.getDestOperands());
}

LogicalResult CEmitter::emitOp(cf::CondBranchOp op) {
  indent();
  os << "if (" << getName(op.getCondition()) << ") {\n";
  {
    IndentScope scope(*this);
    if (failed(emitBranchTo(op.getTrueDest(), op.getTrueDestOperands())))
      return failure();
  }
  indent();
  os << "} else {\n";
  {
    IndentScope scope(*this);
    if (failed(emitBranchTo(op.getFalseDest(), op.getFalseDestOperands())))
      return failure();
  }
  indent();
  os << "}\n";
  return success();
}

LogicalResult CEmitter::emitOp(cf::SwitchOp op) {
  indent();
  os << "switch (" << getName(op.getFlag()) << ") {\n";
  // Case values.
  auto caseValues = op.getCaseValues();
  auto caseValuesRange = caseValues->getValues<APInt>();
  auto caseDests = op.getCaseDestinations();
  for (unsigned i = 0; i < caseDests.size(); ++i) {
    indent();
    os << "case " << caseValuesRange[i].getSExtValue() << ":\n";
    {
      IndentScope scope(*this);
      if (failed(emitBranchTo(caseDests[i], op.getCaseOperands(i))))
        return failure();
    }
  }
  // Default.
  indent();
  os << "default:\n";
  {
    IndentScope scope(*this);
    if (failed(emitBranchTo(op.getDefaultDestination(),
                            op.getDefaultOperands())))
      return failure();
  }
  indent();
  os << "}\n";
  return success();
}

LogicalResult CEmitter::emitOp(scf::IfOp op) {
  // Declare result variables if the if yields values.
  SmallVector<std::string> resultNames;
  for (auto result : op.getResults()) {
    std::string name = freshName();
    indent();
    if (failed(emitType(result.getType())))
      return op.emitError("unsupported scf.if result type");
    os << " " << name << ";\n";
    setName(result, name);
    resultNames.push_back(name);
  }

  indent();
  os << "if (" << getName(op.getCondition()) << ") {\n";
  {
    IndentScope scope(*this);
    if (failed(emitBlock(op.getThenRegion().front())))
      return failure();
  }
  if (!op.getElseRegion().empty()) {
    indent();
    os << "} else {\n";
    {
      IndentScope scope(*this);
      if (failed(emitBlock(op.getElseRegion().front())))
        return failure();
    }
  }
  indent();
  os << "}\n";
  return success();
}

LogicalResult CEmitter::emitOp(scf::YieldOp op) {
  // Assign yielded values to the parent op's result variables.
  Operation *parent = op->getParentOp();
  for (auto [yielded, result] :
       llvm::zip(op.getOperands(), parent->getResults())) {
    indent();
    os << getName(result) << " = " << getName(yielded) << ";\n";
  }
  return success();
}

LogicalResult CEmitter::emitOp(scf::WhileOp op) {
  // Declare result/iter variables.
  SmallVector<std::string> iterNames;
  auto beforeArgs = op.getBeforeArguments();
  for (auto [arg, init] : llvm::zip(beforeArgs, op.getInits())) {
    std::string name = freshName();
    indent();
    if (failed(emitType(arg.getType())))
      return op.emitError("unsupported while iter arg type");
    os << " " << name << " = " << getName(init) << ";\n";
    setName(arg, name);
    iterNames.push_back(name);
  }

  // Map results to the same variables.
  for (auto [result, name] : llvm::zip(op.getResults(), iterNames))
    setName(result, name);

  indent();
  os << "while (1) {\n";
  {
    IndentScope scope(*this);
    // Emit condition region (ends with scf.condition).
    if (failed(emitBlock(op.getBefore().front())))
      return failure();
    // Emit body region (ends with scf.yield that updates iter vars).
    auto afterArgs = op.getAfterArguments();
    for (auto [arg, name] : llvm::zip(afterArgs, iterNames))
      setName(arg, name);
    if (failed(emitBlock(op.getAfter().front())))
      return failure();
  }
  indent();
  os << "}\n";
  return success();
}

LogicalResult CEmitter::emitOp(scf::ConditionOp op) {
  // scf.condition(%cond) %args — if false, break out of while.
  indent();
  os << "if (!" << getName(op.getCondition()) << ") break;\n";
  // The args are forwarded to the after region — they share the same
  // iter variable names, so no assignment needed (the before region
  // already computed them in place).
  return success();
}

LogicalResult CEmitter::emitOp(scf::IndexSwitchOp op) {
  // Declare result variables.
  SmallVector<std::string> resultNames;
  for (auto result : op.getResults()) {
    std::string name = freshName();
    indent();
    if (failed(emitType(result.getType())))
      return op.emitError("unsupported index_switch result type");
    os << " " << name << ";\n";
    setName(result, name);
    resultNames.push_back(name);
  }

  indent();
  os << "switch (" << getName(op.getArg()) << ") {\n";
  for (auto [idx, caseRegion] : llvm::enumerate(op.getCaseRegions())) {
    indent();
    os << "case " << op.getCases()[idx] << ": {\n";
    {
      IndentScope scope(*this);
      if (failed(emitBlock(caseRegion.front())))
        return failure();
    }
    indent();
    os << "} break;\n";
  }
  indent();
  os << "default: {\n";
  {
    IndentScope scope(*this);
    if (failed(emitBlock(op.getDefaultRegion().front())))
      return failure();
  }
  indent();
  os << "} break;\n";
  indent();
  os << "}\n";
  return success();
}

LogicalResult CEmitter::emitOp(ub::PoisonOp op) {
  return emitResult(op.getResult(), "{0}");
}

LogicalResult CEmitter::emitOp(arith::ConstantOp op) {
  auto intAttr = dyn_cast<IntegerAttr>(op.getValue());
  if (!intAttr)
    return op.emitError("unsupported arith.constant attribute kind");
  auto type = intAttr.getType();
  if (auto intTy = dyn_cast<IntegerType>(type);
      intTy && intTy.getWidth() == 1) {
    return emitResult(
        op.getResult(),
        intAttr.getValue().getBoolValue() ? "true" : "false");
  }
  return emitResult(op.getResult(),
                    std::to_string(intAttr.getValue().getSExtValue()));
}

LogicalResult CEmitter::emitOp(arith::XOrIOp op) {
  return emitResult(op.getResult(),
                    getName(op.getLhs()) + " ^ " + getName(op.getRhs()));
}

LogicalResult CEmitter::emitOp(arith::ExtUIOp op) {
  std::string ty = getTypeName(op.getResult().getType());
  if (ty.empty())
    return op.emitError("unsupported extui result type");
  return emitResult(op.getResult(),
                    "(" + ty + ")" + getName(op.getIn()));
}

LogicalResult CEmitter::emitOp(arith::IndexCastUIOp op) {
  std::string ty = getTypeName(op.getResult().getType());
  if (ty.empty())
    return op.emitError("unsupported index_castui result type");
  return emitResult(op.getResult(),
                    "(" + ty + ")" + getName(op.getIn()));
}

LogicalResult CEmitter::emitOp(arith::SelectOp op) {
  return emitResult(op.getResult(),
                    getName(op.getCondition()) + " ? " +
                        getName(op.getTrueValue()) + " : " +
                        getName(op.getFalseValue()));
}

LogicalResult CEmitter::emitOp(ArrayGetOp op) {
  return emitResult(op.getResult(), getName(op.getArray()) + ".data[" +
                                        getName(op.getIndex()) + "]");
}

LogicalResult CEmitter::emitOp(ArraySetOp op) {
  // If the input array has only one use (this op), we can mutate in place.
  if (op.getArray().hasOneUse()) {
    indent();
    os << getName(op.getArray()) << ".data[" << getName(op.getIndex()) << "] = "
       << getName(op.getValue()) << ";\n";
    setName(op.getResult(), getName(op.getArray()));
  } else {
    // Copy, then mutate.
    std::string name = freshName();
    indent();
    if (failed(emitType(op.getResult().getType())))
      return op.emitError("unsupported array type");
    os << " " << name << " = " << getName(op.getArray()) << ";\n";
    indent();
    os << name << ".data[" << getName(op.getIndex()) << "] = "
       << getName(op.getValue()) << ";\n";
    setName(op.getResult(), name);
  }
  return success();
}

LogicalResult CEmitter::emitOp(ConcatOp op) {
  unsigned hiW = cast<BitsType>(op.getHi().getType()).getWidth();
  unsigned loW = cast<BitsType>(op.getLo().getType()).getWidth();
  return emitResult(op.getResult(),
                    "bv_concat(" + getName(op.getHi()) + ", " +
                        std::to_string(hiW) + ", " + getName(op.getLo()) +
                        ", " + std::to_string(loW) + ")");
}

//===----------------------------------------------------------------------===//
// Type emission
//===----------------------------------------------------------------------===//

LogicalResult CEmitter::emitType(Type type) {
  return llvm::TypeSwitch<Type, LogicalResult>(type)
      .Case<IntType>([&](IntType) {
        os << "int64_t";
        return success();
      })
      .Case<BitsType>([&](BitsType t) {
        if (t.getWidth() > 64)
          return failure();
        os << "uint64_t";
        return success();
      })
      .Case<ArrayType>([&](ArrayType t) {
        os << getArrayTypeName(t);
        return success();
      })
      .Case<IntegerType>([&](IntegerType t) {
        if (t.getWidth() == 1) {
          os << "bool";
          return success();
        }
        if (t.getWidth() <= 32) {
          os << "int32_t";
          return success();
        }
        if (t.getWidth() <= 64) {
          os << "int64_t";
          return success();
        }
        return failure();
      })
      .Case<IndexType>([&](IndexType) {
        os << "int64_t";
        return success();
      })
      .Default([&](Type) { return failure(); });
}

std::string CEmitter::getTypeName(Type type) {
  return llvm::TypeSwitch<Type, std::string>(type)
      .Case<IntType>([](IntType) { return "int64_t"; })
      .Case<BitsType>([](BitsType t) -> std::string {
        return t.getWidth() <= 64 ? "uint64_t" : "";
      })
      .Case<ArrayType>(
          [this](ArrayType t) { return getArrayTypeName(t); })
      .Case<IntegerType>([](IntegerType t) -> std::string {
        if (t.getWidth() == 1)
          return "bool";
        if (t.getWidth() <= 32)
          return "int32_t";
        if (t.getWidth() <= 64)
          return "int64_t";
        return "";
      })
      .Case<IndexType>([](IndexType) { return "int64_t"; })
      .Default([](Type) { return std::string(); });
}

//===----------------------------------------------------------------------===//
// Block emission
//===----------------------------------------------------------------------===//

LogicalResult CEmitter::emitBlock(Block &block) {
  for (Operation &op : block) {
    if (failed(emitOperation(&op)))
      return failure();
  }
  return success();
}

//===----------------------------------------------------------------------===//
// Function emission
//===----------------------------------------------------------------------===//

LogicalResult CEmitter::emitOp(func::FuncOp op) {
  if (op.isDeclaration())
    return success();

  // Reset per-function state.
  nextTempId = 0;
  valueNames.clear();
  blockNames.clear();
  nextBlockId = 0;

  auto funcType = op.getFunctionType();

  // Return type.
  if (funcType.getNumResults() == 0) {
    os << "void";
  } else if (funcType.getNumResults() == 1) {
    if (failed(emitType(funcType.getResult(0))))
      return op.emitError("unsupported return type");
  } else {
    return op.emitError("multi-return functions not yet supported");
  }

  os << " " << sanitizeName(op.getName()) << "(";

  // Parameters.
  for (unsigned i = 0; i < funcType.getNumInputs(); ++i) {
    if (i > 0)
      os << ", ";
    if (failed(emitType(funcType.getInput(i))))
      return op.emitError("unsupported parameter type");
    std::string argName = "arg" + std::to_string(i);
    os << " " << argName;
    setName(op.getArgument(i), argName);
  }
  if (funcType.getNumInputs() == 0)
    os << "void";

  os << ") {\n";

  {
    IndentScope scope(*this);

    // Pre-assign names to all blocks and declare block argument variables.
    bool hasMultipleBlocks = op.getBody().getBlocks().size() > 1;
    if (hasMultipleBlocks) {
      for (Block &block : op.getBody()) {
        if (&block == &op.getBody().front())
          continue; // entry block args are function params
        std::string label = getBlockName(&block);
        for (auto arg : block.getArguments()) {
          std::string argName = label + "_arg" + std::to_string(arg.getArgNumber());
          indent();
          if (failed(emitType(arg.getType())))
            return op.emitError("unsupported block argument type");
          os << " " << argName << ";\n";
          setName(arg, argName);
        }
      }
    }

    // Emit all blocks.
    for (Block &block : op.getBody()) {
      if (&block != &op.getBody().front()) {
        // Emit label (unindented relative to body).
        os << getBlockName(&block) << ":;\n";
      }
      if (failed(emitBlock(block)))
        return failure();
    }
  }

  os << "}\n\n";
  return success();
}

LogicalResult CEmitter::emitOp(func::ReturnOp op) {
  indent();
  if (op.getNumOperands() == 0) {
    os << "return;\n";
  } else if (op.getNumOperands() == 1) {
    os << "return " << getName(op.getOperand(0)) << ";\n";
  } else {
    return op.emitError("multi-return not yet supported");
  }
  return success();
}

//===----------------------------------------------------------------------===//
// Header emission
//===----------------------------------------------------------------------===//

LogicalResult CEmitter::emitHeader(ModuleOp module, bool pragmaOnce) {
  if (pragmaOnce)
    os << "#pragma once\n";
  os << "#include \"aslrt.h\"\n\n";

  // Discover and emit array typedefs.
  LogicalResult result = success();
  module.walk([&](Operation *op) {
    if (failed(result))
      return;
    for (Type type : op->getResultTypes()) {
      if (auto arrType = dyn_cast<ArrayType>(type))
        if (failed(emitArrayTypedef(arrType)))
          result = failure();
    }
    for (Type type : op->getOperandTypes()) {
      if (auto arrType = dyn_cast<ArrayType>(type))
        if (failed(emitArrayTypedef(arrType)))
          result = failure();
    }
  });
  if (failed(result))
    return failure();

  // Emit function forward declarations.
  for (auto func : module.getOps<func::FuncOp>()) {
    auto funcType = func.getFunctionType();
    if (funcType.getNumResults() == 0) {
      os << "void";
    } else if (funcType.getNumResults() == 1) {
      if (failed(emitType(funcType.getResult(0))))
        return failure();
    } else {
      continue; // skip multi-return for now
    }
    os << " " << sanitizeName(func.getName()) << "(";
    for (unsigned i = 0; i < funcType.getNumInputs(); ++i) {
      if (i > 0)
        os << ", ";
      if (failed(emitType(funcType.getInput(i))))
        return failure();
    }
    if (funcType.getNumInputs() == 0)
      os << "void";
    os << ");\n";
  }
  os << "\n";

  // Discover and emit global variable declarations.
  llvm::StringMap<Type> globals;
  module.walk([&](ReadGlobalOp op) {
    globals.try_emplace(op.getGlobalName(), op.getResult().getType());
  });
  module.walk([&](WriteGlobalOp op) {
    globals.try_emplace(op.getGlobalName(), op.getValue().getType());
  });
  for (auto &[name, type] : globals) {
    if (failed(emitType(type)))
      return failure();
    os << " " << name << ";\n";
  }
  os << "\n";

  return success();
}

//===----------------------------------------------------------------------===//
// Definition emission
//===----------------------------------------------------------------------===//

LogicalResult CEmitter::emitDefinitions(ModuleOp module) {
  for (auto func : module.getOps<func::FuncOp>()) {
    if (failed(emitOp(func)))
      return failure();
  }
  return success();
}

LogicalResult CEmitter::emitDefinitions(ModuleOp module, unsigned splitIndex,
                                        unsigned splitCount) {
  auto funcs = llvm::to_vector(module.getOps<func::FuncOp>());
  for (auto [i, func] : llvm::enumerate(funcs)) {
    if (i % splitCount == splitIndex) {
      if (failed(emitOp(func)))
        return failure();
    }
  }
  return success();
}

//===----------------------------------------------------------------------===//
// Public API
//===----------------------------------------------------------------------===//

namespace aslkit {

LogicalResult exportCHeader(ModuleOp module, llvm::raw_ostream &os) {
  CEmitter emitter(os);
  return emitter.emitHeader(module, /*pragmaOnce=*/true);
}

LogicalResult
exportC(ModuleOp module,
        llvm::function_ref<llvm::raw_ostream &(unsigned splitIndex)> getStream,
        const ExportCOptions &options) {
  for (unsigned i = 0; i < options.splitCount; ++i) {
    llvm::raw_ostream &os = getStream(i);
    os << "#include \"aslgen.h\"\n\n";
    CEmitter emitter(os);
    if (failed(emitter.emitDefinitions(module, i, options.splitCount)))
      return failure();
  }
  return success();
}

LogicalResult exportC(ModuleOp module, llvm::raw_ostream &os) {
  CEmitter emitter(os);
  if (failed(emitter.emitHeader(module)))
    return failure();
  if (failed(emitter.emitDefinitions(module)))
    return failure();
  return success();
}

//===----------------------------------------------------------------------===//
// ExportC pass
//===----------------------------------------------------------------------===//

namespace {
struct ExportCPass : public PassWrapper<ExportCPass, OperationPass<ModuleOp>> {
  ExportCPass(llvm::raw_ostream &os) : os(os) {}

  StringRef getArgument() const override { return "export-c"; }
  StringRef getDescription() const override {
    return "Emit C code from ASL IR";
  }

  void runOnOperation() override {
    if (failed(exportC(getOperation(), os)))
      signalPassFailure();
  }

private:
  llvm::raw_ostream &os;
};
} // namespace

std::unique_ptr<Pass> createExportCPass() {
  return std::make_unique<ExportCPass>(llvm::outs());
}

std::unique_ptr<Pass> createExportCPass(llvm::raw_ostream &os) {
  return std::make_unique<ExportCPass>(os);
}

} // namespace aslkit
