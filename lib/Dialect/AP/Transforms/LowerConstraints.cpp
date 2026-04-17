#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APPasses.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "slkit/Dialect/AP/APUtils.h"
#include "circt/Dialect/HW/HWOps.h"
#include "circt/Dialect/HW/HWTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/IR/SymbolTable.h"

using namespace mlir;
using namespace slkit::ap;

namespace slkit {
namespace ap {
#define GEN_PASS_DEF_APLOWERCONSTRAINTS
#include "slkit/Dialect/AP/Passes.h.inc"
} // namespace ap
} // namespace slkit

namespace {

// Helpers

static std::optional<int64_t> getConstantIndex(Value val) {
  if (auto cst = val.getDefiningOp<arith::ConstantIndexOp>())
    return cst.value();
  return std::nullopt;
}

static bool setType(Value val, Type newTy) {
  if (val.getType() == newTy)
    return false;
  val.setType(newTy);
  return true;
}

static bool getIntRange(Type ty, int64_t &lo, int64_t &hi) {
  auto intTy = dyn_cast<IntType>(ty);
  if (!intTy || !intTy.isConstrained())
    return false;
  if (intTy.isRange()) {
    lo = intTy.getRangeLo();
    hi = intTy.getRangeHi();
    return true;
  }
  // Set form: bounding range.
  auto vals = intTy.getValues();
  lo = vals[0];
  hi = vals[0];
  for (int64_t v : vals) {
    lo = std::min(lo, v);
    hi = std::max(hi, v);
  }
  return true;
}

static IntType makeRange(MLIRContext *ctx, int64_t lo, int64_t hi) {
  int64_t vals[] = {lo, hi};
  return IntType::get(ctx, /*isRange=*/true, vals);
}

static IntType fourCornersInt(MLIRContext *ctx,
                              int64_t alo, int64_t ahi,
                              int64_t blo, int64_t bhi,
                              llvm::function_ref<int64_t(int64_t, int64_t)> op) {
  int64_t p0 = op(alo, blo), p1 = op(alo, bhi);
  int64_t p2 = op(ahi, blo), p3 = op(ahi, bhi);
  return makeRange(ctx, std::min({p0, p1, p2, p3}),
                        std::max({p0, p1, p2, p3}));
}

// Phase 1: Lower constraint ops

static void processBitsConstrain(BitsConstrainOp op) {
  Value input = op.getInput();
  auto width = getConstantIndex(op.getWidth());

  if (width && *width > 0) {
    auto bitsTy = dyn_cast<BitsType>(input.getType());
    if (!bitsTy || !bitsTy.isConstrained() || bitsTy.getWidth() == *width)
      input.setType(BitsType::get(op.getContext(), *width));
  }

  op.replaceAllUsesWith(input);
}

enum class LowerResult { Lowered, Error };

static LowerResult processIntConstrain(ConstrainOp op) {
  Value input = op.getInput();
  auto exactValues = op.getExactValues();
  auto rangeBounds = op.getRangeBounds();

  if (!exactValues.empty() && !rangeBounds.empty()) {
    op.emitError("mixed exact values and ranges not supported");
    return LowerResult::Error;
  }
  if (rangeBounds.size() > 2) {
    op.emitError("multiple ranges not supported");
    return LowerResult::Error;
  }

  auto intTy = dyn_cast<IntType>(input.getType());
  bool alreadyConstrained = intTy && intTy.isConstrained();

  if (!alreadyConstrained) {
    IntType constrainedTy;
    if (!exactValues.empty()) {
      SmallVector<int64_t> values;
      bool allConst = true;
      for (Value v : exactValues) {
        auto c = getConstantInt(v);
        if (!c) { allConst = false; break; }
        values.push_back(*c);
      }
      if (allConst)
        constrainedTy = IntType::get(op.getContext(), /*isRange=*/false, values);
    } else if (rangeBounds.size() == 2) {
      auto lo = getConstantInt(rangeBounds[0]);
      auto hi = getConstantInt(rangeBounds[1]);
      if (lo && hi) {
        int64_t rangeVals[] = {*lo, *hi};
        constrainedTy =
            IntType::get(op.getContext(), /*isRange=*/true, rangeVals);
      }
    }
    if (constrainedTy)
      input.setType(constrainedTy);
  }

  op.replaceAllUsesWith(input);
  return LowerResult::Lowered;
}

// Phase 2A: Intra-block propagation

// Bidirectional propagation for SameOperandsAndResultType ops.
// If any AP operand or the result is constrained, set all to match.
static bool propagateSameType(Operation *op) {
  if (!op->hasTrait<OpTrait::SameOperandsAndResultType>())
    return false;
  if (op->getNumResults() != 1)
    return false;

  // Find the constrained AP type among operands and result.
  Type constrained;
  for (Value operand : op->getOperands()) {
    Type ty = operand.getType();
    if (auto bits = dyn_cast<BitsType>(ty)) {
      if (bits.isConstrained()) { constrained = ty; break; }
    } else if (auto intTy = dyn_cast<IntType>(ty)) {
      if (intTy.isConstrained()) { constrained = ty; break; }
    }
  }
  if (!constrained) {
    Type resTy = op->getResult(0).getType();
    if (auto bits = dyn_cast<BitsType>(resTy)) {
      if (bits.isConstrained()) constrained = resTy;
    } else if (auto intTy = dyn_cast<IntType>(resTy)) {
      if (intTy.isConstrained()) constrained = resTy;
    }
  }
  if (!constrained)
    return false;

  bool changed = false;
  for (Value operand : op->getOperands())
    if (isa<BitsType, IntType>(operand.getType()))
      changed |= setType(operand, constrained);
  changed |= setType(op->getResult(0), constrained);
  return changed;
}

// Infer bitvector width for ops with custom width rules.
static bool inferBitsWidth(Operation *op) {
  if (op->getNumResults() != 1)
    return false;
  auto resTy = dyn_cast<BitsType>(op->getResult(0).getType());
  if (!resTy || resTy.isConstrained())
    return false;

  auto *ctx = op->getContext();
  std::optional<int64_t> width;

  if (auto fromStatic = dyn_cast<BitsFromStaticOp>(op)) {
    auto inputTy = cast<IntegerType>(fromStatic.getInput().getType());
    width = inputTy.getWidth();
  } else if (auto fromInt = dyn_cast<BitsFromIntOp>(op)) {
    width = getConstantIndex(fromInt.getWidth());
  } else if (auto bitsConst = dyn_cast<BitsConstantOp>(op)) {
    width = bitsConst.getValue().getBitWidth();
  } else if (auto extract = dyn_cast<BitsExtractOp>(op)) {
    width = getConstantIndex(extract.getLength());
  } else if (auto concat = dyn_cast<BitsConcatOp>(op)) {
    int64_t sum = 0;
    bool allKnown = true;
    for (Value input : concat.getInputs()) {
      auto ty = dyn_cast<BitsType>(input.getType());
      if (!ty || !ty.isConstrained()) { allKnown = false; break; }
      sum += ty.getWidth();
    }
    if (allKnown && sum > 0)
      width = sum;
  } else if (auto replicate = dyn_cast<BitsReplicateOp>(op)) {
    auto bvTy = dyn_cast<BitsType>(replicate.getBv().getType());
    auto count = getConstantIndex(replicate.getCount());
    if (bvTy && bvTy.isConstrained() && count)
      width = bvTy.getWidth() * *count;
  } else if (auto zext = dyn_cast<BitsZextOp>(op)) {
    width = getConstantIndex(zext.getWidth());
  } else if (auto sext = dyn_cast<BitsSextOp>(op)) {
    width = getConstantIndex(sext.getWidth());
  } else if (auto trunc = dyn_cast<BitsTruncOp>(op)) {
    width = getConstantIndex(trunc.getWidth());
  } else if (auto zeros = dyn_cast<BitsZerosOp>(op)) {
    width = getConstantIndex(zeros.getWidth());
  } else if (auto ones = dyn_cast<BitsOnesOp>(op)) {
    width = getConstantIndex(ones.getWidth());
  } else if (auto arb = dyn_cast<BitsArbitraryOp>(op)) {
    width = getConstantIndex(arb.getWidth());
  } else if (isa<BitsShlOp, BitsLShrOp, BitsAShrOp>(op)) {
    auto bvTy = dyn_cast<BitsType>(op->getOperand(0).getType());
    if (bvTy && bvTy.isConstrained())
      width = bvTy.getWidth();
  } else if (isa<BitsInjectOp>(op)) {
    auto bvTy = dyn_cast<BitsType>(op->getOperand(0).getType());
    if (bvTy && bvTy.isConstrained())
      width = bvTy.getWidth();
  }

  if (!width || *width <= 0)
    return false;
  return setType(op->getResult(0), BitsType::get(ctx, *width));
}

// Infer integer range for ops with custom range rules.
static bool inferIntRange(Operation *op) {
  if (op->getNumResults() != 1)
    return false;
  auto resTy = dyn_cast<IntType>(op->getResult(0).getType());
  if (!resTy || resTy.isConstrained())
    return false;

  auto *ctx = op->getContext();
  IntType inferred;

  // Constants.
  if (auto constOp = dyn_cast<ConstantOp>(op)) {
    auto c = getConstantInt(constOp.getResult());
    if (c)
      inferred = IntType::get(ctx, /*isRange=*/false,
                              ArrayRef<int64_t>{*c});
  }
  // Conversions from fixed-width.
  else if (auto extsi = dyn_cast<ExtSIOp>(op)) {
    unsigned w = cast<IntegerType>(extsi.getInput().getType()).getWidth();
    if (w > 0 && w < 63)
      inferred = makeRange(ctx, -(1LL << (w - 1)), (1LL << (w - 1)) - 1);
  } else if (auto extui = dyn_cast<ExtUIOp>(op)) {
    unsigned w = cast<IntegerType>(extui.getInput().getType()).getWidth();
    if (w > 0 && w < 63)
      inferred = makeRange(ctx, 0, (1LL << w) - 1);
  }
  // Bitvector-to-integer conversions.
  else if (isa<BitsToUintOp>(op)) {
    auto bvTy = dyn_cast<BitsType>(op->getOperand(0).getType());
    if (bvTy && bvTy.isConstrained() && bvTy.getWidth() < 63)
      inferred = makeRange(ctx, 0, (1LL << bvTy.getWidth()) - 1);
  } else if (isa<BitsToSintOp>(op)) {
    auto bvTy = dyn_cast<BitsType>(op->getOperand(0).getType());
    if (bvTy && bvTy.isConstrained()) {
      int64_t w = bvTy.getWidth();
      if (w > 0 && w < 63)
        inferred = makeRange(ctx, -(1LL << (w - 1)), (1LL << (w - 1)) - 1);
    }
  }
  // Index cast.
  else if (isa<IndexCastOp>(op)) {
    // index -> !ap.int: no static constraint.
  }
  // Binary arithmetic with interval arithmetic.
  else if (isa<AddIOp, SubIOp, MulIOp, DivIOp, FloorDivIOp, CeilDivIOp,
               ModIOp, RemIOp, MinIOp, MaxIOp>(op)) {
    int64_t alo, ahi, blo, bhi;
    bool aOk = getIntRange(op->getOperand(0).getType(), alo, ahi);
    bool bOk = getIntRange(op->getOperand(1).getType(), blo, bhi);

    if (isa<AddIOp>(op) && aOk && bOk)
      inferred = makeRange(ctx, alo + blo, ahi + bhi);
    else if (isa<SubIOp>(op) && aOk && bOk)
      inferred = makeRange(ctx, alo - bhi, ahi - blo);
    else if (isa<MulIOp>(op) && aOk && bOk)
      inferred = fourCornersInt(ctx, alo, ahi, blo, bhi,
                                [](int64_t a, int64_t b) { return a * b; });
    else if (isa<DivIOp>(op) && aOk && bOk && blo != 0 && bhi != 0)
      inferred = fourCornersInt(ctx, alo, ahi, blo, bhi,
                                [](int64_t a, int64_t b) { return a / b; });
    else if (isa<FloorDivIOp>(op) && aOk && bOk && blo > 0)
      inferred = fourCornersInt(ctx, alo, ahi, blo, bhi,
                                [](int64_t a, int64_t b) {
                                  return a >= 0 ? a / b
                                                : (a - b + 1) / b;
                                });
    else if (isa<CeilDivIOp>(op) && aOk && bOk && blo > 0)
      inferred = fourCornersInt(ctx, alo, ahi, blo, bhi,
                                [](int64_t a, int64_t b) {
                                  return a >= 0 ? (a + b - 1) / b
                                                : a / b;
                                });
    else if (isa<ModIOp>(op) && bOk && bhi > 0)
      inferred = makeRange(ctx, 0, bhi - 1);
    else if (isa<RemIOp>(op) && bOk && bhi > 0)
      inferred = makeRange(ctx, -(bhi - 1), bhi - 1);
    else if (isa<MinIOp>(op) && aOk && bOk)
      inferred = makeRange(ctx, std::min(alo, blo), std::min(ahi, bhi));
    else if (isa<MaxIOp>(op) && aOk && bOk)
      inferred = makeRange(ctx, std::max(alo, blo), std::max(ahi, bhi));
  }
  // Unary.
  else if (isa<NegIOp>(op)) {
    int64_t lo, hi;
    if (getIntRange(op->getOperand(0).getType(), lo, hi))
      inferred = makeRange(ctx, -hi, -lo);
  } else if (isa<AbsIOp>(op)) {
    int64_t lo, hi;
    if (getIntRange(op->getOperand(0).getType(), lo, hi))
      inferred = makeRange(ctx, 0, std::max(std::abs(lo), std::abs(hi)));
  }

  if (!inferred)
    return false;
  return setType(op->getResult(0), inferred);
}

// Propagate constrained types through hw.struct and hw.array ops.
static bool inferContainerTypes(Operation *op) {
  bool changed = false;

  if (auto create = dyn_cast<circt::hw::StructCreateOp>(op)) {
    auto structTy = cast<circt::hw::StructType>(create.getResult().getType());
    auto fields = structTy.getElements();
    bool needsUpdate = false;
    SmallVector<circt::hw::StructType::FieldInfo> newFields;
    for (auto [field, operand] :
         llvm::zip_equal(fields, create.getOperands())) {
      Type opTy = operand.getType();
      if (opTy != field.type) {
        newFields.push_back({field.name, opTy});
        needsUpdate = true;
      } else {
        newFields.push_back(field);
      }
    }
    if (needsUpdate) {
      auto newStructTy =
          circt::hw::StructType::get(op->getContext(), newFields);
      changed |= setType(create.getResult(), newStructTy);
    }
  } else if (auto extract = dyn_cast<circt::hw::StructExtractOp>(op)) {
    auto structTy =
        cast<circt::hw::StructType>(extract.getInput().getType());
    Type fieldTy = structTy.getFieldType(extract.getFieldName());
    if (fieldTy)
      changed |= setType(extract.getResult(), fieldTy);
  } else if (auto create = dyn_cast<circt::hw::ArrayCreateOp>(op)) {
    if (create.getNumOperands() > 0) {
      Type elemTy = create.getOperand(0).getType();
      auto arrTy = cast<circt::hw::ArrayType>(create.getResult().getType());
      if (elemTy != arrTy.getElementType()) {
        auto newArrTy =
            circt::hw::ArrayType::get(elemTy, arrTy.getNumElements());
        changed |= setType(create.getResult(), newArrTy);
      }
    }
  } else if (auto get = dyn_cast<circt::hw::ArrayGetOp>(op)) {
    auto arrTy = cast<circt::hw::ArrayType>(get.getInput().getType());
    changed |= setType(get.getResult(), arrTy.getElementType());
  }

  return changed;
}

static bool propagateIntraBlock(ModuleOp module) {
  bool changed = false;
  module.walk([&](Operation *op) {
    changed |= propagateSameType(op);
    changed |= inferBitsWidth(op);
    changed |= inferIntRange(op);
    changed |= inferContainerTypes(op);
  });
  return changed;
}

// Phase 2B: Inter-block propagation

// Propagate types through scf.if results and scf.yield operands.
static bool propagateScfIf(ModuleOp module) {
  bool changed = false;

  module.walk([&](scf::IfOp ifOp) {
    for (unsigned i = 0; i < ifOp.getNumResults(); ++i) {
      Type constrained;

      // Check if the result is already constrained.
      Type resTy = ifOp.getResult(i).getType();
      if (auto b = dyn_cast<BitsType>(resTy)) {
        if (b.isConstrained()) constrained = resTy;
      } else if (auto t = dyn_cast<IntType>(resTy)) {
        if (t.isConstrained()) constrained = resTy;
      }

      // Check yield operands for a constrained type.
      if (!constrained) {
        auto checkYield = [&](Block &block) {
          if (constrained)
            return;
          auto yield = dyn_cast<scf::YieldOp>(block.getTerminator());
          if (!yield || i >= yield.getNumOperands())
            return;
          Type ty = yield.getOperand(i).getType();
          if (auto b = dyn_cast<BitsType>(ty)) {
            if (b.isConstrained()) constrained = ty;
          } else if (auto t = dyn_cast<IntType>(ty)) {
            if (t.isConstrained()) constrained = ty;
          }
        };
        checkYield(ifOp.getThenRegion().front());
        if (ifOp.elseBlock())
          checkYield(ifOp.getElseRegion().front());
      }

      if (!constrained)
        continue;

      // Set result type.
      changed |= setType(ifOp.getResult(i), constrained);

      // Backward: set yield operands to match.
      auto setYield = [&](Block &block) {
        auto yield = dyn_cast<scf::YieldOp>(block.getTerminator());
        if (!yield || i >= yield.getNumOperands())
          return;
        changed |= setType(yield.getOperand(i), constrained);
      };
      setYield(ifOp.getThenRegion().front());
      if (ifOp.elseBlock())
        setYield(ifOp.getElseRegion().front());
    }
  });

  return changed;
}

// Propagate through cf.br/cf.cond_br block arguments.
static bool propagateBranchArgs(ModuleOp module) {
  bool changed = false;

  module.walk([&](Operation *op) {
    auto branchOp = dyn_cast<BranchOpInterface>(op);
    if (!branchOp)
      return;

    for (unsigned succIdx = 0; succIdx < op->getNumSuccessors(); ++succIdx) {
      Block *succ = op->getSuccessor(succIdx);
      auto operands = branchOp.getSuccessorOperands(succIdx);

      for (unsigned i = 0; i < operands.size(); ++i) {
        Value operand = operands[i];
        if (i >= succ->getNumArguments())
          continue;
        BlockArgument arg = succ->getArgument(i);

        Type opTy = operand.getType();
        Type argTy = arg.getType();

        // Forward: operand constrained -> set arg.
        auto isConstrained = [](Type ty) {
          if (auto b = dyn_cast<BitsType>(ty)) return b.isConstrained();
          if (auto t = dyn_cast<IntType>(ty)) return t.isConstrained();
          return false;
        };

        if (isConstrained(opTy) && !isConstrained(argTy))
          changed |= setType(arg, opTy);
        else if (isConstrained(argTy) && !isConstrained(opTy))
          changed |= setType(operand, argTy);
      }
    }
  });

  return changed;
}

// Update function signatures from entry block args and return ops.
// Returns true if any signature changed.
static bool updateFuncTypes(ModuleOp module) {
  bool changed = false;

  for (auto func : module.getOps<func::FuncOp>()) {
    if (func.isExternal())
      continue;

    auto argTypes = func.getBody().front().getArgumentTypes();

    // Collect return types: take constrained type from any return op.
    SmallVector<Type> resultTypes(func.getNumResults());
    for (unsigned i = 0; i < func.getNumResults(); ++i)
      resultTypes[i] = func.getResultTypes()[i];

    func.walk([&](func::ReturnOp ret) {
      for (unsigned i = 0; i < ret.getNumOperands(); ++i) {
        Type ty = ret.getOperand(i).getType();
        auto isConstrained = [](Type ty) {
          if (auto b = dyn_cast<BitsType>(ty)) return b.isConstrained();
          if (auto t = dyn_cast<IntType>(ty)) return t.isConstrained();
          return false;
        };
        if (isConstrained(ty))
          resultTypes[i] = ty;
      }
    });

    auto funcType = FunctionType::get(func.getContext(), argTypes, resultTypes);
    if (func.getFunctionType() != funcType) {
      func.setFunctionType(funcType);
      changed = true;
    }
  }

  return changed;
}

// Propagate callee signatures to call sites and call operands.
static bool updateCallSites(ModuleOp module) {
  bool changed = false;
  SymbolTableCollection symbolTable;

  module.walk([&](func::CallOp call) {
    auto func = symbolTable.lookupNearestSymbolFrom<func::FuncOp>(
        call, call.getCalleeAttr());
    if (!func)
      return;

    auto funcType = func.getFunctionType();

    // Forward: callee return types -> call result types.
    for (unsigned i = 0; i < call.getNumResults(); ++i)
      changed |= setType(call.getResult(i), funcType.getResult(i));

    // Backward: callee arg types -> call operand types.
    for (unsigned i = 0; i < funcType.getNumInputs(); ++i) {
      if (i >= call.getNumOperands())
        break;
      Type expected = funcType.getInput(i);
      auto isConstrained = [](Type ty) {
        if (auto b = dyn_cast<BitsType>(ty)) return b.isConstrained();
        if (auto t = dyn_cast<IntType>(ty)) return t.isConstrained();
        return false;
      };
      if (isConstrained(expected))
        changed |= setType(call.getOperand(i), expected);
    }
  });

  return changed;
}

// Backward: set return operand types from function return types.
static bool propagateReturnTypes(ModuleOp module) {
  bool changed = false;
  for (auto func : module.getOps<func::FuncOp>()) {
    if (func.isExternal())
      continue;
    auto funcType = func.getFunctionType();
    func.walk([&](func::ReturnOp ret) {
      for (unsigned i = 0; i < ret.getNumOperands(); ++i) {
        if (i >= funcType.getNumResults())
          break;
        Type expected = funcType.getResult(i);
        auto isConstrained = [](Type ty) {
          if (auto b = dyn_cast<BitsType>(ty)) return b.isConstrained();
          if (auto t = dyn_cast<IntType>(ty)) return t.isConstrained();
          return false;
        };
        if (isConstrained(expected))
          changed |= setType(ret.getOperand(i), expected);
      }
    });
  }
  return changed;
}

// Propagate types through scf.while init/yield/block-arg boundaries.
// The yield (after region) determines the block arg type. If the init
// operand has a different type, we note it for later cast insertion.
static bool propagateScfWhile(ModuleOp module) {
  bool changed = false;

  module.walk([&](scf::WhileOp whileOp) {
    auto &beforeBlock = whileOp.getBefore().front();
    auto afterYield =
        cast<scf::YieldOp>(whileOp.getAfter().back().getTerminator());

    for (unsigned i = 0; i < beforeBlock.getNumArguments(); ++i) {
      BlockArgument arg = beforeBlock.getArgument(i);

      // The yield from the after region determines the steady-state type.
      Type yieldTy = (i < afterYield.getNumOperands())
                         ? afterYield.getOperand(i).getType()
                         : arg.getType();

      // If the yield is constrained, propagate to block arg and result.
      auto isConstrained = [](Type ty) {
        if (auto b = dyn_cast<BitsType>(ty)) return b.isConstrained();
        if (auto t = dyn_cast<IntType>(ty)) return t.isConstrained();
        return false;
      };

      Type target = isConstrained(yieldTy) ? yieldTy : arg.getType();
      if (isConstrained(target)) {
        changed |= setType(arg, target);
        if (i < whileOp.getNumResults())
          changed |= setType(whileOp.getResult(i), target);
      }
    }
  });

  return changed;
}

static bool propagateInterBlock(ModuleOp module) {
  bool changed = false;
  changed |= propagateScfIf(module);
  changed |= propagateScfWhile(module);
  changed |= propagateBranchArgs(module);
  changed |= updateFuncTypes(module);
  changed |= updateCallSites(module);
  changed |= propagateReturnTypes(module);
  return changed;
}

// Phase 3: Insert casts at scf.while boundaries where types disagree.
// The fixpoint determined the "correct" type for each block arg (from the
// yield). Init operands that don't match get an unrealized_conversion_cast.
static void fixupScfWhileBoundaries(ModuleOp module) {
  module.walk([&](scf::WhileOp whileOp) {
    auto &beforeBlock = whileOp.getBefore().front();
    auto inits = whileOp.getInits();

    for (unsigned i = 0; i < beforeBlock.getNumArguments(); ++i) {
      Type argTy = beforeBlock.getArgument(i).getType();
      if (i >= inits.size())
        continue;
      Value init = inits[i];
      if (init.getType() == argTy)
        continue;

      // Insert a cast before the scf.while to convert the init operand.
      OpBuilder builder(whileOp);
      auto cast = UnrealizedConversionCastOp::create(builder,
          whileOp.getLoc(), TypeRange{argTy}, ValueRange{init});
      whileOp->setOperand(i, cast.getResult(0));
    }

    // Also fix yield -> before block arg mismatches in the after region.
    auto afterYield =
        cast<scf::YieldOp>(whileOp.getAfter().back().getTerminator());
    for (unsigned i = 0; i < afterYield.getNumOperands(); ++i) {
      if (i >= beforeBlock.getNumArguments())
        continue;
      Type argTy = beforeBlock.getArgument(i).getType();
      Value yieldVal = afterYield.getOperand(i);
      if (yieldVal.getType() == argTy)
        continue;

      OpBuilder builder(afterYield);
      auto cast = UnrealizedConversionCastOp::create(builder,
          afterYield.getLoc(), TypeRange{argTy}, ValueRange{yieldVal});
      afterYield.setOperand(i, cast.getResult(0));
    }

    // Fix scf.condition operands -> before block arg mismatches.
    auto condOp =
        cast<scf::ConditionOp>(whileOp.getBefore().back().getTerminator());
    // scf.condition args start at index 1 (index 0 is the condition i1).
    for (unsigned i = 0; i < condOp.getArgs().size(); ++i) {
      if (i >= beforeBlock.getNumArguments())
        continue;
      Type argTy = beforeBlock.getArgument(i).getType();
      Value condArg = condOp.getArgs()[i];
      if (condArg.getType() == argTy)
        continue;

      OpBuilder builder(condOp);
      auto castOp = UnrealizedConversionCastOp::create(builder,
          condOp.getLoc(), TypeRange{argTy}, ValueRange{condArg});
      // scf.condition args are at operand index 1+i.
      condOp->setOperand(1 + i, castOp.getResult(0));
    }
  });
}

// Pass

struct LowerConstraintsPass
    : public slkit::ap::impl::APLowerConstraintsBase<LowerConstraintsPass> {
  using Base::Base;
  void runOnOperation() override;
};

} // namespace

void LowerConstraintsPass::runOnOperation() {
  auto module = getOperation();

  // Phase 1: Lower constraint ops.
  for (auto func : module.getOps<func::FuncOp>()) {
    if (func.isExternal())
      continue;

    SmallVector<Operation *> toErase;
    bool hadError = false;

    func.walk([&](Operation *op) {
      if (auto bco = dyn_cast<BitsConstrainOp>(op)) {
        processBitsConstrain(bco);
        toErase.push_back(op);
      } else if (auto co = dyn_cast<ConstrainOp>(op)) {
        if (processIntConstrain(co) == LowerResult::Error)
          hadError = true;
        else
          toErase.push_back(op);
      }
    });

    if (hadError)
      return signalPassFailure();

    for (auto *op : toErase)
      op->erase();
  }

  // Phase 2: Fixpoint propagation.
  for (int iter = 0; iter < 32; ++iter) {
    bool changed = false;
    changed |= propagateIntraBlock(module);
    changed |= propagateInterBlock(module);
    if (!changed)
      break;
  }

  // Phase 3: Insert casts at loop boundaries where types disagree.
  fixupScfWhileBoundaries(module);
}
