#include "slkit/Conversion/ConversionPasses.h"
#include "circt/Dialect/HW/HWOps.h"
#include "circt/Dialect/HW/HWTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/EmitC/IR/EmitC.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"

using namespace mlir;
using namespace circt::hw;

namespace slkit {
#define GEN_PASS_DEF_HWTOEMITC
#include "slkit/Conversion/Passes.h.inc"
} // namespace slkit

namespace {

// Return a mangled name for an HW type suitable for use as a C identifier.
std::string mangleType(Type ty) {
  if (auto intTy = dyn_cast<IntegerType>(ty))
    return "i" + std::to_string(intTy.getWidth());
  if (isa<IndexType>(ty))
    return "idx";
  if (auto structTy = dyn_cast<StructType>(ty)) {
    std::string result = "s";
    for (auto &field : structTy.getElements())
      result += "_" + field.name.getValue().str() + "_" + mangleType(field.type);
    return result;
  }
  if (auto arrayTy = dyn_cast<ArrayType>(ty)) {
    return "a" + std::to_string(arrayTy.getNumElements()) + "x" +
           mangleType(arrayTy.getElementType());
  }
  if (auto opaqueTy = dyn_cast<emitc::OpaqueType>(ty))
    return opaqueTy.getValue().str();
  // Fallback: use the MLIR type printer.
  std::string result;
  llvm::raw_string_ostream os(result);
  ty.print(os);
  for (char &c : result)
    if (!llvm::isAlnum(c))
      c = '_';
  return result;
}

// Return the C type name for an MLIR type (used in typedef generation).
std::string toCTypeName(Type ty) {
  if (auto intTy = dyn_cast<IntegerType>(ty)) {
    unsigned w = intTy.getWidth();
    if (w == 1)
      return "bool";
    return "int" + std::to_string(w) + "_t";
  }
  if (isa<IndexType>(ty))
    return "size_t";
  if (isa<StructType>(ty) || isa<ArrayType>(ty))
    return "sl_" + mangleType(ty);
  if (auto opaqueTy = dyn_cast<emitc::OpaqueType>(ty))
    return opaqueTy.getValue().str();
  return "/* unsupported */";
}

// Return the emitc.opaque name for an HW aggregate type.
std::string opaqueTypeName(Type ty) { return "sl_" + mangleType(ty); }

// Convert an HW type to its EmitC equivalent. Non-HW types pass through.
Type convertType(MLIRContext *ctx, Type ty) {
  if (isa<StructType>(ty) || isa<ArrayType>(ty))
    return emitc::OpaqueType::get(ctx, opaqueTypeName(ty));
  return ty;
}

// Recursively collect all HW aggregate types used in `ty`.
// Inner types are collected before outer types (topological order).
void collectHWTypes(Type ty, SetVector<Type> &types) {
  if (auto structTy = dyn_cast<StructType>(ty)) {
    for (auto &field : structTy.getElements())
      collectHWTypes(field.type, types);
    types.insert(ty);
  } else if (auto arrayTy = dyn_cast<ArrayType>(ty)) {
    collectHWTypes(arrayTy.getElementType(), types);
    types.insert(ty);
  }
}

// Generate a C typedef string for an HW type.
// Structs: typedef struct { T1 f1; T2 f2; } name;
// Arrays:  typedef struct { T v[N]; } name;  (wrapped for value semantics)
std::string generateTypedef(Type ty) {
  std::string name = opaqueTypeName(ty);
  if (auto structTy = dyn_cast<StructType>(ty)) {
    std::string result = "typedef struct { ";
    for (auto &field : structTy.getElements())
      result +=
          toCTypeName(field.type) + " " + field.name.getValue().str() + "; ";
    result += "} " + name + ";";
    return result;
  }
  if (auto arrayTy = dyn_cast<ArrayType>(ty)) {
    std::string result = "typedef struct { " +
                         toCTypeName(arrayTy.getElementType()) + " v[" +
                         std::to_string(arrayTy.getNumElements()) + "]; } " +
                         name + ";";
    return result;
  }
  return "/* unsupported type */";
}

// Create an emitc.variable for a given opaque type and return the lvalue.
Value createVariable(OpBuilder &builder, Location loc,
                     emitc::OpaqueType opaqueType) {
  auto lvalueType = emitc::LValueType::get(opaqueType);
  auto initAttr = emitc::OpaqueAttr::get(builder.getContext(), "");
  return emitc::VariableOp::create(builder, loc, lvalueType, initAttr);
}

// Spill an SSA value into a fresh emitc local variable. Returns the lvalue.
Value spillToVariable(OpBuilder &builder, Location loc, Value val,
                      emitc::OpaqueType opaqueType) {
  Value var = createVariable(builder, loc, opaqueType);
  emitc::AssignOp::create(builder, loc, var, val);
  return var;
}

// Ensure an index value has a standard EmitC-compatible integer width.
// HW array ops use ceil(log2(N))-bit indices which may not be standard.
Value widenIndex(OpBuilder &builder, Location loc, Value index) {
  auto intTy = dyn_cast<IntegerType>(index.getType());
  if (!intTy)
    return index;
  unsigned w = intTy.getWidth();
  if (w == 1 || w == 8 || w == 16 || w == 32 || w == 64)
    return index;
  auto i32 = IntegerType::get(builder.getContext(), 32);
  return arith::ExtUIOp::create(builder, loc, i32, index);
}

// Build an inner array type + member "v" access for an array wrapper struct.
Value getInnerArray(OpBuilder &builder, Location loc, Value var,
                    ArrayType arrayTy) {
  MLIRContext *ctx = builder.getContext();
  Type elemType = convertType(ctx, arrayTy.getElementType());
  auto innerArrayType = emitc::ArrayType::get(
      ctx, {(int64_t)arrayTy.getNumElements()}, elemType);
  return emitc::MemberOp::create(builder, loc, innerArrayType, "v", var);
}

struct HWToEmitCPass : public slkit::impl::HWToEmitCBase<HWToEmitCPass> {
  using Base::Base;
  void runOnOperation() override;

private:
  void convertStructCreate(StructCreateOp op, StructType structTy);
  void convertStructExtract(StructExtractOp op, StructType structTy);
  void convertStructInject(StructInjectOp op, StructType structTy);
  void convertStructExplode(StructExplodeOp op, StructType structTy);
  void convertArrayCreate(ArrayCreateOp op, ArrayType arrayTy);
  void convertArrayGet(ArrayGetOp op, ArrayType arrayTy);
  void convertArrayInject(ArrayInjectOp op, ArrayType arrayTy);
  void convertAggregateConstant(AggregateConstantOp op, Type hwTy);
};

} // namespace

// hw.struct_create (%a, %b) : !hw.struct<x: i32, y: i64>
void HWToEmitCPass::convertStructCreate(StructCreateOp op,
                                         StructType structTy) {
  OpBuilder builder(op);
  Location loc = op.getLoc();
  MLIRContext *ctx = op.getContext();
  auto opaqueType = cast<emitc::OpaqueType>(convertType(ctx, structTy));

  Value var = createVariable(builder, loc, opaqueType);

  for (auto [field, input] :
       llvm::zip(structTy.getElements(), op.getInput())) {
    Type fieldEmitcType = convertType(ctx, field.type);
    auto memberLvalue = emitc::LValueType::get(fieldEmitcType);
    Value member =
        emitc::MemberOp::create(builder, loc, memberLvalue, field.name, var);
    emitc::AssignOp::create(builder, loc, member, input);
  }

  Value loaded = emitc::LoadOp::create(builder, loc, opaqueType, var);
  op.getResult().replaceAllUsesWith(loaded);
  op.erase();
}

// hw.struct_extract %s["x"] : !hw.struct<x: i32, y: i64>
void HWToEmitCPass::convertStructExtract(StructExtractOp op,
                                          StructType structTy) {
  OpBuilder builder(op);
  Location loc = op.getLoc();
  MLIRContext *ctx = op.getContext();
  auto opaqueType = cast<emitc::OpaqueType>(convertType(ctx, structTy));

  // Use raw operand access: the typed getInput() accessor asserts the
  // value has StructType, which fails if a preceding op already converted
  // it to emitc.opaque.
  Value input = op->getOperand(0);
  Value var = spillToVariable(builder, loc, input, opaqueType);

  // Use saved structTy + fieldIndex to get the field name and type, since
  // the input Value's type may already have been converted to emitc.opaque.
  unsigned fieldIdx = op.getFieldIndex();
  auto &field = structTy.getElements()[fieldIdx];
  Type resultEmitcType = convertType(ctx, field.type);
  auto memberLvalue = emitc::LValueType::get(resultEmitcType);
  Value member =
      emitc::MemberOp::create(builder, loc, memberLvalue, field.name, var);
  Value loaded = emitc::LoadOp::create(builder, loc, resultEmitcType, member);
  op.getResult().replaceAllUsesWith(loaded);
  op.erase();
}

// hw.struct_inject %s["x"], %val : !hw.struct<x: i32, y: i64>
void HWToEmitCPass::convertStructInject(StructInjectOp op,
                                         StructType structTy) {
  OpBuilder builder(op);
  Location loc = op.getLoc();
  MLIRContext *ctx = op.getContext();
  auto opaqueType = cast<emitc::OpaqueType>(convertType(ctx, structTy));

  Value input = op->getOperand(0);
  Value var = spillToVariable(builder, loc, input, opaqueType);

  unsigned fieldIdx = op.getFieldIndex();
  auto &field = structTy.getElements()[fieldIdx];
  Type fieldEmitcType = convertType(ctx, field.type);
  auto memberLvalue = emitc::LValueType::get(fieldEmitcType);
  Value member =
      emitc::MemberOp::create(builder, loc, memberLvalue, field.name, var);
  emitc::AssignOp::create(builder, loc, member, op->getOperand(1));

  Value loaded = emitc::LoadOp::create(builder, loc, opaqueType, var);
  op.getResult().replaceAllUsesWith(loaded);
  op.erase();
}

// hw.struct_explode %s : !hw.struct<x: i32, y: i64>
void HWToEmitCPass::convertStructExplode(StructExplodeOp op,
                                          StructType structTy) {
  OpBuilder builder(op);
  Location loc = op.getLoc();
  MLIRContext *ctx = op.getContext();
  auto opaqueType = cast<emitc::OpaqueType>(convertType(ctx, structTy));

  Value input = op->getOperand(0);
  Value var = spillToVariable(builder, loc, input, opaqueType);

  auto fields = structTy.getElements();
  for (auto [i, field] : llvm::enumerate(fields)) {
    Type fieldEmitcType = convertType(ctx, field.type);
    auto memberLvalue = emitc::LValueType::get(fieldEmitcType);
    Value member =
        emitc::MemberOp::create(builder, loc, memberLvalue, field.name, var);
    Value loaded = emitc::LoadOp::create(builder, loc, fieldEmitcType, member);
    op->getResult(i).replaceAllUsesWith(loaded);
  }
  op.erase();
}

// hw.array_create %a, %b, %c : i32
void HWToEmitCPass::convertArrayCreate(ArrayCreateOp op, ArrayType arrayTy) {
  OpBuilder builder(op);
  Location loc = op.getLoc();
  MLIRContext *ctx = op.getContext();
  auto opaqueType = cast<emitc::OpaqueType>(convertType(ctx, arrayTy));

  Value var = createVariable(builder, loc, opaqueType);
  Value arrField = getInnerArray(builder, loc, var, arrayTy);

  Type elemType = convertType(ctx, arrayTy.getElementType());

  // hw.array_create operands are in reverse order (high index first).
  auto inputs = op.getInputs();
  size_t numElems = arrayTy.getNumElements();
  for (size_t i = 0; i < numElems; ++i) {
    auto idxAttr = builder.getIndexAttr(numElems - 1 - i);
    Value idx = arith::ConstantOp::create(builder, loc, idxAttr);
    auto elemLvalue = emitc::LValueType::get(elemType);
    Value elem =
        emitc::SubscriptOp::create(builder, loc, elemLvalue, arrField, idx);
    emitc::AssignOp::create(builder, loc, elem, inputs[i]);
  }

  Value loaded = emitc::LoadOp::create(builder, loc, opaqueType, var);
  op.getResult().replaceAllUsesWith(loaded);
  op.erase();
}

// hw.array_get %arr[%idx] : !hw.array<3xi32>, i2
void HWToEmitCPass::convertArrayGet(ArrayGetOp op, ArrayType arrayTy) {
  OpBuilder builder(op);
  Location loc = op.getLoc();
  MLIRContext *ctx = op.getContext();
  auto opaqueType = cast<emitc::OpaqueType>(convertType(ctx, arrayTy));

  Value input = op->getOperand(0);
  Value var = spillToVariable(builder, loc, input, opaqueType);
  Value arrField = getInnerArray(builder, loc, var, arrayTy);

  Type elemType = convertType(ctx, arrayTy.getElementType());
  Value index = widenIndex(builder, loc, op->getOperand(1));
  auto elemLvalue = emitc::LValueType::get(elemType);
  Value elem =
      emitc::SubscriptOp::create(builder, loc, elemLvalue, arrField, index);
  Value loaded = emitc::LoadOp::create(builder, loc, elemType, elem);
  op.getResult().replaceAllUsesWith(loaded);
  op.erase();
}

// hw.array_inject %arr[%idx], %val : !hw.array<3xi32>, i2
void HWToEmitCPass::convertArrayInject(ArrayInjectOp op, ArrayType arrayTy) {
  OpBuilder builder(op);
  Location loc = op.getLoc();
  MLIRContext *ctx = op.getContext();
  auto opaqueType = cast<emitc::OpaqueType>(convertType(ctx, arrayTy));

  Value input = op->getOperand(0);
  Value var = spillToVariable(builder, loc, input, opaqueType);
  Value arrField = getInnerArray(builder, loc, var, arrayTy);

  Type elemType = convertType(ctx, arrayTy.getElementType());
  Value index = widenIndex(builder, loc, op->getOperand(1));
  auto elemLvalue = emitc::LValueType::get(elemType);
  Value elem =
      emitc::SubscriptOp::create(builder, loc, elemLvalue, arrField, index);
  emitc::AssignOp::create(builder, loc, elem, op->getOperand(2));

  Value loaded = emitc::LoadOp::create(builder, loc, opaqueType, var);
  op.getResult().replaceAllUsesWith(loaded);
  op.erase();
}

// hw.aggregate_constant [1, 2, 3] : !hw.struct<...> or !hw.array<...>
void HWToEmitCPass::convertAggregateConstant(AggregateConstantOp op,
                                              Type hwTy) {
  OpBuilder builder(op);
  Location loc = op.getLoc();
  auto opaqueType = cast<emitc::OpaqueType>(convertType(op.getContext(), hwTy));

  // Build a C compound literal string from the aggregate fields.
  std::function<std::string(Attribute, Type)> buildLiteral =
      [&](Attribute attr, Type ty) -> std::string {
    if (auto intAttr = dyn_cast<IntegerAttr>(attr))
      return std::to_string(intAttr.getValue().getSExtValue());
    if (auto arrAttr = dyn_cast<ArrayAttr>(attr)) {
      if (auto structTy = dyn_cast<StructType>(ty)) {
        auto fields = structTy.getElements();
        std::string result = "((" + toCTypeName(ty) + "){";
        for (auto [i, elem] : llvm::enumerate(arrAttr)) {
          if (i > 0)
            result += ", ";
          result += "." + fields[i].name.getValue().str() + " = " +
                    buildLiteral(elem, fields[i].type);
        }
        result += "})";
        return result;
      }
      if (auto arrayTy = dyn_cast<ArrayType>(ty)) {
        Type elemTy = arrayTy.getElementType();
        std::string result = "((" + toCTypeName(ty) + "){.v = {";
        for (auto [i, elem] : llvm::enumerate(arrAttr)) {
          if (i > 0)
            result += ", ";
          result += buildLiteral(elem, elemTy);
        }
        result += "}})";
        return result;
      }
    }
    return "0";
  };

  std::string literal = buildLiteral(op.getFieldsAttr(), hwTy);
  auto opaqueAttr = emitc::OpaqueAttr::get(builder.getContext(), literal);
  Value cst = emitc::ConstantOp::create(builder, loc, opaqueType, opaqueAttr);
  op.getResult().replaceAllUsesWith(cst);
  op.erase();
}

void HWToEmitCPass::runOnOperation() {
  auto module = getOperation();
  MLIRContext *ctx = module.getContext();
  bool failed = false;

  // Phase 1: Collect all HW aggregate types used in the module.
  SetVector<Type> hwTypes;
  module.walk([&](Operation *op) {
    for (Type ty : op->getResultTypes())
      collectHWTypes(ty, hwTypes);
    for (Type ty : op->getOperandTypes())
      collectHWTypes(ty, hwTypes);
    if (auto funcOp = dyn_cast<func::FuncOp>(op)) {
      for (Type ty : funcOp.getArgumentTypes())
        collectHWTypes(ty, hwTypes);
      for (Type ty : funcOp.getResultTypes())
        collectHWTypes(ty, hwTypes);
    }
  });

  // Phase 2: Emit C type declarations at the top of the module.
  // Types are already in topological order (inner types collected before outer).
  if (!hwTypes.empty()) {
    OpBuilder moduleBuilder(module.getBody(), module.getBody()->begin());
    Location loc = module.getLoc();

    emitc::IncludeOp::create(moduleBuilder, loc, "stdint.h",
                              /*isStandard=*/true);
    emitc::IncludeOp::create(moduleBuilder, loc, "stdbool.h",
                              /*isStandard=*/true);

    for (Type ty : hwTypes) {
      std::string typedefStr = generateTypedef(ty);
      emitc::VerbatimOp::create(moduleBuilder, loc, typedefStr);
    }
  }

  // Phase 3: Collect HW ops and snapshot their original types before any
  // conversion. This is necessary because converting one op (e.g.
  // struct_create) changes its result type, which would break a downstream
  // op (e.g. struct_extract) that tries to read the hw type from its input.
  using StructCreateInfo = std::pair<StructCreateOp, StructType>;
  using StructExtractInfo = std::pair<StructExtractOp, StructType>;
  using StructInjectInfo = std::pair<StructInjectOp, StructType>;
  using StructExplodeInfo = std::pair<StructExplodeOp, StructType>;
  using ArrayCreateInfo = std::pair<ArrayCreateOp, ArrayType>;
  using ArrayGetInfo = std::pair<ArrayGetOp, ArrayType>;
  using ArrayInjectInfo = std::pair<ArrayInjectOp, ArrayType>;
  using AggConstantInfo = std::pair<AggregateConstantOp, Type>;

  SmallVector<StructCreateInfo> structCreates;
  SmallVector<StructExtractInfo> structExtracts;
  SmallVector<StructInjectInfo> structInjects;
  SmallVector<StructExplodeInfo> structExplodes;
  SmallVector<ArrayCreateInfo> arrayCreates;
  SmallVector<ArrayGetInfo> arrayGets;
  SmallVector<ArrayInjectInfo> arrayInjects;
  SmallVector<AggConstantInfo> aggConstants;

  module.walk([&](Operation *op) {
    if (auto o = dyn_cast<StructCreateOp>(op))
      structCreates.push_back(
          {o, cast<StructType>(o.getResult().getType())});
    else if (auto o = dyn_cast<StructExtractOp>(op))
      structExtracts.push_back(
          {o, cast<StructType>(o.getInput().getType())});
    else if (auto o = dyn_cast<StructInjectOp>(op))
      structInjects.push_back(
          {o, cast<StructType>(o.getInput().getType())});
    else if (auto o = dyn_cast<StructExplodeOp>(op))
      structExplodes.push_back(
          {o, cast<StructType>(o.getInput().getType())});
    else if (auto o = dyn_cast<ArrayCreateOp>(op))
      arrayCreates.push_back(
          {o, cast<ArrayType>(o.getResult().getType())});
    else if (auto o = dyn_cast<ArrayGetOp>(op))
      arrayGets.push_back(
          {o, cast<ArrayType>(o.getInput().getType())});
    else if (auto o = dyn_cast<ArrayInjectOp>(op))
      arrayInjects.push_back(
          {o, cast<ArrayType>(o.getInput().getType())});
    else if (auto o = dyn_cast<AggregateConstantOp>(op))
      aggConstants.push_back({o, o.getResult().getType()});
  });

  // Phase 4: Convert HW operations.
  for (auto [op, ty] : aggConstants)
    convertAggregateConstant(op, ty);
  for (auto [op, ty] : structCreates)
    convertStructCreate(op, ty);
  for (auto [op, ty] : structExtracts)
    convertStructExtract(op, ty);
  for (auto [op, ty] : structInjects)
    convertStructInject(op, ty);
  for (auto [op, ty] : structExplodes)
    convertStructExplode(op, ty);
  for (auto [op, ty] : arrayCreates)
    convertArrayCreate(op, ty);
  for (auto [op, ty] : arrayGets)
    convertArrayGet(op, ty);
  for (auto [op, ty] : arrayInjects)
    convertArrayInject(op, ty);

  // Phase 5: Convert remaining HW types throughout the module. After
  // converting all HW ops, some values may still carry HW types: function
  // arguments, block arguments, and results of non-HW operations (e.g.
  // func.call returning a struct).
  for (auto funcOp : module.getOps<func::FuncOp>()) {
    funcOp.walk([&](Block *block) {
      for (auto &arg : block->getArguments()) {
        Type newType = convertType(ctx, arg.getType());
        if (newType != arg.getType())
          arg.setType(newType);
      }
    });

    // Update result types on operations that still carry HW types (e.g.
    // func.call whose callee signature changed).
    funcOp.walk([&](Operation *inner) {
      for (OpResult result : inner->getResults()) {
        Type newType = convertType(ctx, result.getType());
        if (newType != result.getType())
          result.setType(newType);
      }
    });

    SmallVector<Type> argTypes, resultTypes;
    for (Type ty : funcOp.getArgumentTypes())
      argTypes.push_back(convertType(ctx, ty));
    for (Type ty : funcOp.getResultTypes())
      resultTypes.push_back(convertType(ctx, ty));
    funcOp.setFunctionType(FunctionType::get(ctx, argTypes, resultTypes));
  }

  // Check for any remaining unconverted HW ops.
  module.walk([&](Operation *op) {
    if (isa<ArrayConcatOp>(op)) {
      op->emitOpError("hw.array_concat not yet supported by HWToEmitC");
      failed = true;
    } else if (isa<ArraySliceOp>(op)) {
      op->emitOpError("hw.array_slice not yet supported by HWToEmitC");
      failed = true;
    }
  });

  if (failed)
    return signalPassFailure();
}
