//===- Conversion.cpp - Static IR to the smt dialect ----------------------===//
//
// The comb operations go through CombToSMT, except comb.mux, whose operands
// may be structures, and division and remainder, whose results for a zero
// divisor CombToSMT leaves to a fresh constant. A division by zero gives zero
// and a remainder by zero gives the dividend, as in the Lean model.
// Aggregates, enumerations, arith, and the remaining operations have patterns
// here, written for values that a structure turns into several. A cut
// becomes uninterpreted functions of the environment and its operands, and a
// choice a declared constant. With a flat memory, the environment is an array
// of bytes, the memory accesses of the user configurations read and write it,
// and the other cuts leave it unchanged.
//
//===----------------------------------------------------------------------===//

#include "Conversion.h"

#include "circt/Conversion/CombToSMT.h"
#include "circt/Conversion/HWToSMT.h"
#include "circt/Dialect/Comb/CombOps.h"
#include "circt/Dialect/HW/HWOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/Func/Transforms/FuncConversions.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/SMT/IR/SMTOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Transforms/Passes.h"
#include "llvm/ADT/StringSet.h"

using namespace mlir;
using namespace isakit::smtlib;
namespace ISA = isakit::isa;
namespace comb = circt::comb;
namespace hw = circt::hw;

SortConverter::SortConverter(ArrayRef<std::string> outcomes)
    : outcomes(outcomes.begin(), outcomes.end()) {
  addConversion([](Type type) -> std::optional<Type> {
    if (llvm::isa<smt::SMTDialect>(type.getDialect()))
      return type;
    return std::nullopt;
  });
  circt::populateHWToSMTTypeConverter(*this);
  addConversion(
      [](IntegerType type,
         SmallVectorImpl<Type> &results) -> std::optional<LogicalResult> {
        if (type.getWidth() != 0)
          return std::nullopt;
        return success();
      });
  addConversion([](IndexType type) -> Type {
    return smt::BitVectorType::get(type.getContext(), 64);
  });
  addConversion([this](ISA::EnumType type) -> Type {
    return smt::BitVectorType::get(type.getContext(), enumWidth(type));
  });
  addConversion([this](hw::ArrayType type, SmallVectorImpl<Type> &results)
                    -> std::optional<LogicalResult> {
    SmallVector<Type> elements;
    if (failed(convertType(type.getElementType(), elements)))
      return failure();
    if (type.getNumElements() == 1) {
      results.append(elements);
      return success();
    }
    auto index = smt::BitVectorType::get(
        type.getContext(), llvm::Log2_64_Ceil(type.getNumElements()));
    for (Type element : elements)
      results.push_back(smt::ArrayType::get(type.getContext(), index, element));
    return success();
  });
  addConversion(
      [this](hw::StructType type,
             SmallVectorImpl<Type> &results) -> std::optional<LogicalResult> {
        for (auto field : type.getElements())
          if (failed(convertType(field.type, results)))
            return failure();
        return success();
      });
}

SmallVector<StringRef> SortConverter::labels(ISA::EnumType type) const {
  SmallVector<StringRef> result;
  if (type.getName().getValue() == "Outcome") {
    for (const std::string &label : outcomes)
      result.push_back(label);
    return result;
  }
  for (Attribute label : type.getLabels())
    result.push_back(cast<StringAttr>(label).getValue());
  return result;
}

unsigned SortConverter::enumWidth(ISA::EnumType type) const {
  return std::max(1u, llvm::Log2_64_Ceil(labels(type).size()));
}

std::optional<unsigned> SortConverter::labelIndex(ISA::EnumType type,
                                                  StringRef label) const {
  SmallVector<StringRef> all = labels(type);
  auto it = llvm::find(all, label);
  if (it == all.end())
    return std::nullopt;
  return it - all.begin();
}

SmallVector<Type> SortConverter::sorts(Type type) const {
  SmallVector<Type> result;
  [[maybe_unused]] LogicalResult converted = convertType(type, result);
  assert(succeeded(converted) && "type without SMT sorts");
  return result;
}

SmallVector<Value> SortConverter::defaults(OpBuilder &b, Location loc,
                                           Type type) const {
  SmallVector<Value> result;
  if (auto structType = dyn_cast<hw::StructType>(type)) {
    for (auto field : structType.getElements())
      result.append(defaults(b, loc, field.type));
    return result;
  }
  if (auto array = dyn_cast<hw::ArrayType>(type)) {
    SmallVector<Value> elements = defaults(b, loc, array.getElementType());
    if (array.getNumElements() == 1)
      return elements;
    for (auto [sort, element] : llvm::zip(sorts(type), elements))
      result.push_back(smt::ArrayBroadcastOp::create(b, loc, sort, element));
    return result;
  }
  for (Type sort : sorts(type))
    result.push_back(smt::BVConstantOp::create(
        b, loc, 0, cast<smt::BitVectorType>(sort).getWidth()));
  return result;
}

std::string isakit::smtlib::symbolPart(StringRef name) {
  std::string result;
  for (char c : name)
    result += (llvm::isAlnum(c) || c == '_') ? c : '_';
  return result.empty() ? "_" : result;
}

void isakit::smtlib::sortNames(Type type, const std::string &prefix,
                               SmallVectorImpl<std::string> &names) {
  if (auto structType = dyn_cast<hw::StructType>(type)) {
    for (auto field : structType.getElements())
      sortNames(field.type, prefix + "." + symbolPart(field.name.getValue()),
                names);
    return;
  }
  if (auto array = dyn_cast<hw::ArrayType>(type)) {
    sortNames(array.getElementType(), prefix, names);
    return;
  }
  if (type.isInteger(0))
    return;
  names.push_back(prefix);
}

Value isakit::smtlib::resize(OpBuilder &b, Location loc, Value v,
                             unsigned width, bool isSigned) {
  unsigned from = cast<smt::BitVectorType>(v.getType()).getWidth();
  if (from == width)
    return v;
  if (width < from)
    return smt::ExtractOp::create(
        b, loc, smt::BitVectorType::get(b.getContext(), width), 0, v);
  unsigned extra = width - from;
  Value padding;
  if (isSigned) {
    Value sign = smt::ExtractOp::create(
        b, loc, smt::BitVectorType::get(b.getContext(), 1), from - 1, v);
    padding = extra == 1 ? sign : smt::RepeatOp::create(b, loc, extra, sign);
  } else {
    padding = smt::BVConstantOp::create(b, loc, 0, extra);
  }
  return smt::ConcatOp::create(b, loc, padding, v);
}

/// Threads the environment through the operations of a block and returns the
/// environment at its end.
static Value threadBlock(Block &block, Value env) {
  auto containsCut = [](Operation *op) {
    return op->walk([](ISA::CutOp) { return WalkResult::interrupt(); })
        .wasInterrupted();
  };
  for (Operation &op : llvm::make_early_inc_range(block)) {
    OpBuilder b(&op);
    Location loc = op.getLoc();
    if (auto cut = dyn_cast<ISA::CutOp>(op)) {
      SmallVector<Value> args(cut.getArgs());
      args.push_back(env);
      SmallVector<Type> types(cut.getResultTypes());
      types.push_back(env.getType());
      auto next =
          ISA::CutOp::create(b, loc, types, cut.getCalleeAttr(), args,
                             cut.getSetterAttr(), cut.getParametersAttr());
      next->setDiscardableAttrs(cut->getDiscardableAttrDictionary());
      cut.replaceAllUsesWith(next.getResults().drop_back());
      cut.erase();
      env = next.getResults().back();
      continue;
    }
    if (!isa<scf::IfOp, scf::IndexSwitchOp>(op) || !containsCut(&op))
      continue;
    SmallVector<Type> types(op.getResultTypes());
    types.push_back(env.getType());
    Operation *next;
    if (auto ifOp = dyn_cast<scf::IfOp>(op)) {
      auto nextIf = scf::IfOp::create(b, loc, types, ifOp.getCondition(),
                                      /*addThenBlock=*/false,
                                      /*addElseBlock=*/false);
      nextIf.getThenRegion().takeBody(ifOp.getThenRegion());
      if (ifOp.getElseRegion().empty()) {
        Block *block = new Block();
        nextIf.getElseRegion().push_back(block);
        OpBuilder end = OpBuilder::atBlockEnd(block);
        scf::YieldOp::create(end, loc);
      } else {
        nextIf.getElseRegion().takeBody(ifOp.getElseRegion());
      }
      next = nextIf;
    } else {
      auto switchOp = cast<scf::IndexSwitchOp>(op);
      auto nextSwitch = scf::IndexSwitchOp::create(
          b, loc, types, switchOp.getArg(), switchOp.getCases(),
          switchOp.getNumCases());
      nextSwitch.getDefaultRegion().takeBody(switchOp.getDefaultRegion());
      for (auto [to, from] :
           llvm::zip(nextSwitch.getCaseRegions(), switchOp.getCaseRegions()))
        to.takeBody(from);
      next = nextSwitch;
    }
    for (Region &region : next->getRegions()) {
      Block &inner = region.front();
      Value out = threadBlock(inner, env);
      Operation *yield = inner.getTerminator();
      yield->insertOperands(yield->getNumOperands(), out);
    }
    op.replaceAllUsesWith(next->getResults().drop_back());
    op.erase();
    env = next->getResults().back();
  }
  return env;
}

void isakit::smtlib::threadEnvironment(func::FuncOp func, Type env) {
  unsigned position = func.getNumArguments();
  (void)func.insertArgument(position, env, {}, func.getLoc());
  (void)func.insertResult(func.getNumResults(), env, {});
  Block &entry = func.getBody().front();
  Value out = threadBlock(entry, entry.getArgument(position));
  Operation *ret = entry.getTerminator();
  ret->insertOperands(ret->getNumOperands(), out);
}

void isakit::smtlib::flattenControlFlow(func::FuncOp func) {
  SmallVector<Operation *> ops;
  func.walk([&](Operation *op) {
    if (llvm::isa<scf::IfOp, scf::IndexSwitchOp>(op))
      ops.push_back(op);
  });
  // The walk visits nested operations first, so each operation hoists the
  // operations of the regions it contains after they have been flattened.
  for (Operation *op : ops) {
    Location loc = op->getLoc();
    auto hoist = [&](Region &region) {
      Block &block = region.front();
      Operation *yield = block.getTerminator();
      op->getBlock()->getOperations().splice(
          Block::iterator(op), block.getOperations(), block.begin(),
          Block::iterator(yield));
      return SmallVector<Value>(yield->getOperands());
    };
    OpBuilder b(op);
    SmallVector<Value> results;
    if (auto ifOp = dyn_cast<scf::IfOp>(op)) {
      SmallVector<Value> thenValues = hoist(ifOp.getThenRegion());
      SmallVector<Value> elseValues;
      if (!ifOp.getElseRegion().empty())
        elseValues = hoist(ifOp.getElseRegion());
      for (auto [t, e] : llvm::zip(thenValues, elseValues))
        results.push_back(
            arith::SelectOp::create(b, loc, ifOp.getCondition(), t, e));
    } else {
      auto switchOp = cast<scf::IndexSwitchOp>(op);
      results = hoist(switchOp.getDefaultRegion());
      for (auto [value, region] :
           llvm::zip(switchOp.getCases(), switchOp.getCaseRegions())) {
        SmallVector<Value> values = hoist(region);
        Value key = arith::ConstantIndexOp::create(b, loc, value);
        Value matches = arith::CmpIOp::create(b, loc, arith::CmpIPredicate::eq,
                                              switchOp.getArg(), key);
        for (auto [result, v] : llvm::zip(results, values))
          result = arith::SelectOp::create(b, loc, matches, v, result);
      }
    }
    op->replaceAllUsesWith(results);
    op->erase();
  }
}

namespace {

bool isConstant(Value v, uint64_t value) {
  auto constant = v.getDefiningOp<smt::BVConstantOp>();
  return constant && constant.getValue().getValue() == value;
}

Value toBool(OpBuilder &b, Location loc, Value bit) {
  if (auto ite = bit.getDefiningOp<smt::IteOp>())
    if (isConstant(ite.getThenValue(), 1) && isConstant(ite.getElseValue(), 0))
      return ite.getCond();
  return smt::EqOp::create(b, loc, bit,
                           smt::BVConstantOp::create(b, loc, 1, 1));
}

Value toBit(OpBuilder &b, Location loc, Value boolean) {
  return smt::IteOp::create(b, loc, boolean,
                            smt::BVConstantOp::create(b, loc, 1, 1),
                            smt::BVConstantOp::create(b, loc, 0, 1));
}

SmallVector<Value> flatten(ArrayRef<ValueRange> ranges) {
  SmallVector<Value> result;
  for (ValueRange range : ranges)
    result.append(range.begin(), range.end());
  return result;
}

/// Returns the position of the first sort of a field of a structure.
unsigned fieldOffset(const SortConverter &converter, hw::StructType type,
                     unsigned index) {
  unsigned offset = 0;
  for (auto field : type.getElements().take_front(index))
    offset += converter.sorts(field.type).size();
  return offset;
}

template <typename Op> struct Pattern : OpConversionPattern<Op> {
  Pattern(SortConverter &converter, MLIRContext *context,
          PatternBenefit benefit = 1)
      : OpConversionPattern<Op>(converter, context, benefit) {}

  const SortConverter &sorts() const {
    return *this->template getTypeConverter<SortConverter>();
  }
};

template <typename Op, typename Target> struct DivisionPattern : Pattern<Op> {
  using Pattern<Op>::Pattern;
  LogicalResult
  matchAndRewrite(Op op, typename Op::Adaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    Location loc = op.getLoc();
    Value rhs = adaptor.getRhs();
    Value result = Target::create(rewriter, loc, adaptor.getLhs(), rhs);
    auto divisor = rhs.template getDefiningOp<smt::BVConstantOp>();
    bool isDivision = std::is_same_v<Target, smt::BVUDivOp> ||
                      std::is_same_v<Target, smt::BVSDivOp>;
    if (isDivision && !(divisor && !divisor.getValue().getValue().isZero())) {
      Value zero = smt::BVConstantOp::create(
          rewriter, loc, 0, cast<smt::BitVectorType>(rhs.getType()).getWidth());
      result = smt::IteOp::create(rewriter, loc,
                                  smt::EqOp::create(rewriter, loc, rhs, zero),
                                  zero, result);
    }
    rewriter.replaceOp(op, result);
    return success();
  }
};

struct ConstantPattern : Pattern<hw::ConstantOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(hw::ConstantOp op, OpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    if (op.getType().getIntOrFloatBitWidth() == 0) {
      rewriter.replaceOpWithMultiple(op, {ValueRange()});
      return success();
    }
    rewriter.replaceOpWithNewOp<smt::BVConstantOp>(op, op.getValue());
    return success();
  }
};

struct ArithConstantPattern : Pattern<arith::ConstantOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(arith::ConstantOp op, OpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    auto integer = dyn_cast<IntegerAttr>(op.getValue());
    if (!integer)
      return failure();
    APInt value = integer.getValue();
    if (isa<IndexType>(op.getType()))
      value = value.zextOrTrunc(64);
    rewriter.replaceOpWithNewOp<smt::BVConstantOp>(op, value);
    return success();
  }
};

template <typename Op, typename Target> struct BitwisePattern : Pattern<Op> {
  using Pattern<Op>::Pattern;
  LogicalResult
  matchAndRewrite(Op op, typename Op::Adaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    rewriter.replaceOpWithNewOp<Target>(op, adaptor.getLhs(), adaptor.getRhs());
    return success();
  }
};

/// Extensions, truncations, and casts between integers and indices.
template <typename Op> struct ResizePattern : Pattern<Op> {
  using Pattern<Op>::Pattern;
  LogicalResult
  matchAndRewrite(Op op, typename Op::Adaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    auto type = dyn_cast_or_null<smt::BitVectorType>(
        this->getTypeConverter()->convertType(op.getType()));
    if (!type)
      return failure();
    rewriter.replaceOp(op, resize(rewriter, op.getLoc(), adaptor.getIn(),
                                  type.getWidth(),
                                  std::is_same_v<Op, arith::ExtSIOp>));
    return success();
  }
};

struct CmpPattern : Pattern<arith::CmpIOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(arith::CmpIOp op, OpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    Location loc = op.getLoc();
    Value lhs = adaptor.getLhs(), rhs = adaptor.getRhs();
    Value result;
    using P = arith::CmpIPredicate;
    using Q = smt::BVCmpPredicate;
    switch (op.getPredicate()) {
    case P::eq:
      result = smt::EqOp::create(rewriter, loc, lhs, rhs);
      break;
    case P::ne:
      result = smt::DistinctOp::create(rewriter, loc, lhs, rhs);
      break;
    default: {
      static const std::pair<P, Q> predicates[] = {
          {P::slt, Q::slt}, {P::sle, Q::sle}, {P::sgt, Q::sgt},
          {P::sge, Q::sge}, {P::ult, Q::ult}, {P::ule, Q::ule},
          {P::ugt, Q::ugt}, {P::uge, Q::uge}};
      for (auto [from, to] : predicates)
        if (from == op.getPredicate())
          result = smt::BVCmpOp::create(rewriter, loc, to, lhs, rhs);
    }
    }
    rewriter.replaceOp(op, toBit(rewriter, loc, result));
    return success();
  }
};

/// A select of each sort of the selected type.
template <typename Op> struct SelectPattern : Pattern<Op> {
  using Pattern<Op>::Pattern;
  LogicalResult matchAndRewrite(
      Op op, typename Op::template GenericAdaptor<ArrayRef<ValueRange>> adaptor,
      ConversionPatternRewriter &rewriter) const override {
    ArrayRef<ValueRange> operands = adaptor.getOperands();
    Location loc = op.getLoc();
    Value condition = toBool(rewriter, loc, operands[0].front());
    SmallVector<Value> results;
    for (auto [t, f] : llvm::zip(operands[1], operands[2]))
      results.push_back(smt::IteOp::create(rewriter, loc, condition, t, f));
    rewriter.replaceOpWithMultiple(op, {results});
    return success();
  }
};

struct StructCreatePattern : Pattern<hw::StructCreateOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(hw::StructCreateOp op, OneToNOpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    rewriter.replaceOpWithMultiple(op, {flatten(adaptor.getInput())});
    return success();
  }
};

struct StructExtractPattern : Pattern<hw::StructExtractOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(hw::StructExtractOp op, OneToNOpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    auto type = cast<hw::StructType>(op.getInput().getType());
    unsigned offset = fieldOffset(sorts(), type, op.getFieldIndex());
    unsigned size = sorts().sorts(op.getType()).size();
    rewriter.replaceOpWithMultiple(
        op, {SmallVector<Value>(adaptor.getInput().slice(offset, size))});
    return success();
  }
};

struct StructInjectPattern : Pattern<hw::StructInjectOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(hw::StructInjectOp op, OneToNOpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    auto type = cast<hw::StructType>(op.getInput().getType());
    unsigned offset = fieldOffset(sorts(), type, op.getFieldIndex());
    SmallVector<Value> values(adaptor.getInput());
    llvm::copy(adaptor.getNewValue(), values.begin() + offset);
    rewriter.replaceOpWithMultiple(op, {values});
    return success();
  }
};

struct StructExplodePattern : Pattern<hw::StructExplodeOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(hw::StructExplodeOp op, OneToNOpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    ValueRange input = adaptor.getInput();
    SmallVector<SmallVector<Value>> results;
    unsigned offset = 0;
    for (Value result : op.getResults()) {
      unsigned size = sorts().sorts(result.getType()).size();
      results.emplace_back(input.slice(offset, size));
      offset += size;
    }
    rewriter.replaceOpWithMultiple(op, std::move(results));
    return success();
  }
};

/// Builds an array from its elements, where the element at index k is the
/// element N-1-k of the list as in hw.array_create.
SmallVector<Value> buildArray(OpBuilder &b, Location loc,
                              const SortConverter &converter,
                              hw::ArrayType type,
                              ArrayRef<SmallVector<Value>> elements) {
  if (type.getNumElements() == 1)
    return elements.front();
  SmallVector<Value> arrays = converter.defaults(b, loc, type);
  unsigned width = llvm::Log2_64_Ceil(type.getNumElements());
  for (auto [i, element] : llvm::enumerate(llvm::reverse(elements))) {
    Value index = smt::BVConstantOp::create(b, loc, i, width);
    for (auto [array, v] : llvm::zip(arrays, element))
      array = smt::ArrayStoreOp::create(b, loc, array, index, v);
  }
  return arrays;
}

struct ArrayCreatePattern : Pattern<hw::ArrayCreateOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(hw::ArrayCreateOp op, OneToNOpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    SmallVector<SmallVector<Value>> elements;
    for (ValueRange element : adaptor.getInputs())
      elements.emplace_back(element);
    rewriter.replaceOpWithMultiple(
        op,
        {buildArray(rewriter, op.getLoc(), sorts(), op.getType(), elements)});
    return success();
  }
};

struct ArrayGetPattern : Pattern<hw::ArrayGetOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(hw::ArrayGetOp op, OneToNOpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    auto type = cast<hw::ArrayType>(op.getInput().getType());
    if (type.getNumElements() == 1) {
      rewriter.replaceOpWithMultiple(op,
                                     {SmallVector<Value>(adaptor.getInput())});
      return success();
    }
    SmallVector<Value> results;
    for (Value array : adaptor.getInput())
      results.push_back(smt::ArraySelectOp::create(rewriter, op.getLoc(), array,
                                                   adaptor.getIndex().front()));
    rewriter.replaceOpWithMultiple(op, {results});
    return success();
  }
};

struct ArrayInjectPattern : Pattern<hw::ArrayInjectOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(hw::ArrayInjectOp op, OneToNOpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    if (cast<hw::ArrayType>(op.getInput().getType()).getNumElements() == 1) {
      rewriter.replaceOpWithMultiple(
          op, {SmallVector<Value>(adaptor.getElement())});
      return success();
    }
    SmallVector<Value> results;
    for (auto [array, element] :
         llvm::zip(adaptor.getInput(), adaptor.getElement()))
      results.push_back(smt::ArrayStoreOp::create(
          rewriter, op.getLoc(), array, adaptor.getIndex().front(), element));
    rewriter.replaceOpWithMultiple(op, {results});
    return success();
  }
};

struct AggregateConstantPattern : Pattern<hw::AggregateConstantOp> {
  using Pattern::Pattern;

  FailureOr<SmallVector<Value>> build(OpBuilder &b, Location loc,
                                      Attribute attr, Type type) const {
    if (auto integer = dyn_cast<IntegerAttr>(attr)) {
      if (integer.getValue().getBitWidth() == 0)
        return SmallVector<Value>();
      return SmallVector<Value>{
          smt::BVConstantOp::create(b, loc, integer.getValue())};
    }
    if (auto label = dyn_cast<StringAttr>(attr)) {
      auto enumType = cast<ISA::EnumType>(type);
      std::optional<unsigned> index =
          sorts().labelIndex(enumType, label.getValue());
      if (!index)
        return failure();
      return SmallVector<Value>{smt::BVConstantOp::create(
          b, loc, *index, sorts().enumWidth(enumType))};
    }
    auto elements = cast<ArrayAttr>(attr);
    if (auto structType = dyn_cast<hw::StructType>(type)) {
      SmallVector<Value> result;
      for (auto [e, field] : llvm::zip(elements, structType.getElements())) {
        FailureOr<SmallVector<Value>> values = build(b, loc, e, field.type);
        if (failed(values))
          return failure();
        result.append(*values);
      }
      return result;
    }
    auto array = cast<hw::ArrayType>(type);
    SmallVector<SmallVector<Value>> values;
    for (Attribute e : elements) {
      FailureOr<SmallVector<Value>> value =
          build(b, loc, e, array.getElementType());
      if (failed(value))
        return failure();
      values.push_back(*value);
    }
    return buildArray(b, loc, sorts(), array, values);
  }

  LogicalResult
  matchAndRewrite(hw::AggregateConstantOp op, OneToNOpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    FailureOr<SmallVector<Value>> values =
        build(rewriter, op.getLoc(), op.getFieldsAttr(), op.getType());
    if (failed(values))
      return failure();
    rewriter.replaceOpWithMultiple(op, {*values});
    return success();
  }
};

struct EnumConstantPattern : Pattern<ISA::EnumConstantOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(ISA::EnumConstantOp op, OpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    auto type = cast<ISA::EnumType>(op.getType());
    std::optional<unsigned> index = sorts().labelIndex(type, op.getLabel());
    if (!index)
      return failure();
    rewriter.replaceOpWithNewOp<smt::BVConstantOp>(op, *index,
                                                   sorts().enumWidth(type));
    return success();
  }
};

struct EnumEqPattern : Pattern<ISA::EnumEqOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(ISA::EnumEqOp op, OpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    Location loc = op.getLoc();
    rewriter.replaceOp(op,
                       toBit(rewriter, loc,
                             smt::EqOp::create(rewriter, loc, adaptor.getLhs(),
                                               adaptor.getRhs())));
    return success();
  }
};

/// Replaces each enumeration among values of a type, taken from the front of
/// `values`, that is past the last label with the first label. The elements
/// of an array of several elements are left as they are.
void clampLabels(OpBuilder &b, Location loc, const SortConverter &converter,
                 Type type, MutableArrayRef<Value> &values) {
  if (auto structType = dyn_cast<hw::StructType>(type)) {
    for (auto field : structType.getElements())
      clampLabels(b, loc, converter, field.type, values);
    return;
  }
  if (auto array = dyn_cast<hw::ArrayType>(type)) {
    if (array.getNumElements() == 1)
      clampLabels(b, loc, converter, array.getElementType(), values);
    else
      values = values.drop_front(converter.sorts(type).size());
    return;
  }
  unsigned count = converter.sorts(type).size();
  auto enumType = dyn_cast<ISA::EnumType>(type);
  if (enumType && count == 1) {
    unsigned width = converter.enumWidth(enumType);
    uint64_t size = converter.labels(enumType).size();
    if (size < (uint64_t(1) << width)) {
      Value v = values.front();
      Value valid = smt::BVCmpOp::create(
          b, loc, smt::BVCmpPredicate::ule, v,
          smt::BVConstantOp::create(b, loc, size - 1, width));
      values.front() = smt::IteOp::create(
          b, loc, valid, v, smt::BVConstantOp::create(b, loc, 0, width));
    }
  }
  values = values.drop_front(count);
}

/// Returns a 64-bit constant.
Value constant64(OpBuilder &b, Location loc, uint64_t value) {
  return smt::BVConstantOp::create(b, loc, value, 64);
}

/// Returns the `width` bits at an address of a flat memory, with the byte at
/// the address least significant.
Value readMemory(OpBuilder &b, Location loc, Value memory, Value address,
                 unsigned width) {
  Value result;
  for (unsigned i = 0; i < width / 8; ++i) {
    Value at = i ? smt::BVAddOp::create(b, loc, address, constant64(b, loc, i))
                 : address;
    Value byte = smt::ArraySelectOp::create(b, loc, memory, at);
    result = result ? smt::ConcatOp::create(b, loc, byte, result) : byte;
  }
  return result;
}

/// Returns a flat memory with the bytes of a value at an address, the least
/// significant byte at the address.
Value writeMemory(OpBuilder &b, Location loc, Value memory, Value address,
                  Value value) {
  unsigned width = cast<smt::BitVectorType>(value.getType()).getWidth();
  auto byteType = smt::BitVectorType::get(b.getContext(), 8);
  for (unsigned i = 0; i < width / 8; ++i) {
    Value at = i ? smt::BVAddOp::create(b, loc, address, constant64(b, loc, i))
                 : address;
    Value byte = smt::ExtractOp::create(b, loc, byteType, 8 * i, value);
    memory = smt::ArrayStoreOp::create(b, loc, memory, at, byte);
  }
  return memory;
}

/// The callees of the memory accesses that a flat memory answers.
constexpr llvm::StringLiteral memoryCallees[] = {
    "Mem",          "X86::Read_Memory", "X86::Write_Memory", "mem_read",
    "mem_write_ea", "mem_write_value",  "exception_vaddr"};

/// The results and the next memory of a cut on a flat memory.
struct MemoryEffect {
  SmallVector<SmallVector<Value>> results;
  Value memory;
};

/// Returns the effect of a cut that accesses a flat memory, which is one of
/// the memory accesses that the Lean model answers from Isakit.MemEnv, or
/// nothing for another cut.
std::optional<MemoryEffect> memoryEffect(OpBuilder &b, Location loc,
                                         const SortConverter &converter,
                                         ISA::CutOp op,
                                         ArrayRef<ValueRange> args) {
  Value memory = args.back().front();
  SmallVector<Type> ops(op.getArgs().drop_back().getTypes());
  SmallVector<Type> results(op.getResults().drop_back().getTypes());
  StringRef callee = op.getCallee();
  auto byteWidth = [](Type type) -> std::optional<unsigned> {
    auto integer = dyn_cast_or_null<IntegerType>(type);
    if (!integer || integer.getWidth() == 0 || integer.getWidth() % 8)
      return std::nullopt;
    return integer.getWidth();
  };
  // The flattened values of a field of a structure operand, if it has one
  // of a type.
  auto field = [&](unsigned operand, StringRef name,
                   Type type) -> std::optional<ValueRange> {
    auto structType = dyn_cast<hw::StructType>(ops[operand]);
    if (!structType)
      return std::nullopt;
    for (auto [i, f] : llvm::enumerate(structType.getElements()))
      if (f.name.getValue() == name && f.type == type)
        return args[operand].slice(fieldOffset(converter, structType, i),
                                   converter.sorts(type).size());
    return std::nullopt;
  };
  auto i64 = IntegerType::get(op.getContext(), 64);
  auto address = [&](unsigned operand, StringRef name) -> std::optional<Value> {
    if (std::optional<ValueRange> v = field(operand, name, i64))
      return v->front();
    return std::nullopt;
  };
  // The type of the value of a `result` structure of three fields named tag,
  // Ok, and Err, or null.
  auto fieldOf = [](hw::StructType type, StringRef name) -> Type {
    for (auto f : type.getElements())
      if (f.name.getValue() == name)
        return f.type;
    return {};
  };
  auto okType = [&](Type type) -> Type {
    auto structType = dyn_cast<hw::StructType>(type);
    if (!structType || structType.getElements().size() != 3)
      return {};
    auto tag = dyn_cast_or_null<ISA::EnumType>(fieldOf(structType, "tag"));
    if (!tag ||
        !llvm::is_contained(tag.getLabels(),
                            StringAttr::get(op.getContext(), "Ok")) ||
        !fieldOf(structType, "Err"))
      return {};
    return fieldOf(structType, "Ok");
  };
  // The flattened `result` structure of type `type` with the value Ok.
  auto ok = [&](Type type, ArrayRef<Value> value) {
    SmallVector<Value> values;
    for (auto f : cast<hw::StructType>(type).getElements()) {
      if (f.name.getValue() == "tag") {
        auto tag = cast<ISA::EnumType>(f.type);
        values.push_back(smt::BVConstantOp::create(
            b, loc, *converter.labelIndex(tag, "Ok"),
            converter.enumWidth(tag)));
      } else if (f.name.getValue() == "Ok") {
        values.append(value.begin(), value.end());
      } else {
        values.append(converter.defaults(b, loc, f.type));
      }
    }
    return values;
  };

  if (callee == "Mem") {
    unsigned at = op.getSetter() ? 1 : 0;
    std::optional<unsigned> width = byteWidth(
        op.getSetter() ? (ops.empty() ? Type() : ops.front())
                       : (results.empty() ? Type() : results.front()));
    if (ops.size() != at + 2 || !ops[at].isInteger(64) ||
        results.size() != (op.getSetter() ? 0u : 1u) || !width)
      return std::nullopt;
    if (op.getSetter())
      return MemoryEffect{{},
                          writeMemory(b, loc, memory, args[1].front(),
                                      args[0].front())};
    return MemoryEffect{
        {{readMemory(b, loc, memory, args[0].front(), *width)}}, memory};
  }
  if (callee == "X86::Read_Memory" && ops.size() == 2 &&
      ops[0].isInteger(64) && results.size() == 1) {
    std::optional<unsigned> width = byteWidth(results.front());
    if (!width)
      return std::nullopt;
    return MemoryEffect{
        {{readMemory(b, loc, memory, args[0].front(), *width)}}, memory};
  }
  if (callee == "X86::Write_Memory" && ops.size() == 3 &&
      ops[0].isInteger(64) && byteWidth(ops[2]) && results.empty())
    return MemoryEffect{
        {}, writeMemory(b, loc, memory, args[0].front(), args[2].front())};
  if (callee == "mem_read" && ops.size() == 8 && results.size() == 1) {
    std::optional<Value> at = address(3, "Physaddr");
    std::optional<unsigned> width = byteWidth(okType(results.front()));
    if (!at || !width)
      return std::nullopt;
    return MemoryEffect{
        {ok(results.front(), {readMemory(b, loc, memory, *at, *width)})},
        memory};
  }
  if (callee == "mem_write_ea" && ops.size() == 8 && results.size() == 1 &&
      address(0, "Physaddr") && okType(results.front()))
    return MemoryEffect{
        {ok(results.front(),
            converter.defaults(b, loc, okType(results.front())))},
        memory};
  if (callee == "mem_write_value" && ops.size() == 9 && byteWidth(ops[2]) &&
      results.size() == 1 && okType(results.front()) &&
      okType(results.front()).isInteger(1)) {
    std::optional<Value> at = address(0, "Physaddr");
    if (!at)
      return std::nullopt;
    return MemoryEffect{
        {ok(results.front(), {smt::BVConstantOp::create(b, loc, 1, 1)})},
        writeMemory(b, loc, memory, *at, args[2].front())};
  }
  if (callee == "exception_vaddr" && ops.size() == 4 && results.size() == 1 &&
      results.front().isInteger(64)) {
    std::optional<Value> virt = address(1, "Virtaddr");
    std::optional<Value> base = address(2, "Physaddr");
    std::optional<Value> phys = address(3, "Physaddr");
    if (!virt || !base || !phys)
      return std::nullopt;
    Value offset = smt::BVAddOp::create(
        b, loc, *phys, smt::BVNegOp::create(b, loc, *base));
    return MemoryEffect{{{smt::BVAddOp::create(b, loc, *virt, offset)}},
                        memory};
  }
  return std::nullopt;
}

/// A cut with the environment as its last operand and result becomes an
/// uninterpreted function of the environment and the other operands for
/// each sort of its results and one for the next environment. With a flat
/// memory, a memory access reads or writes the memory, and another cut leaves
/// it unchanged and has no function for it.
struct CutPattern : Pattern<ISA::CutOp> {
  CutPattern(SortConverter &converter, MLIRContext *context, bool flatMemory,
             SmallVectorImpl<std::string> &fallbacks)
      : Pattern(converter, context), flatMemory(flatMemory),
        fallbacks(fallbacks) {}

  bool flatMemory;
  /// The callees of the memory accesses whose signatures memoryEffect does
  /// not recognize.
  SmallVectorImpl<std::string> &fallbacks;

  LogicalResult
  matchAndRewrite(ISA::CutOp op, OneToNOpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    auto symbol = op->getAttrOfType<StringAttr>(symbolAttr);
    if (!symbol)
      return failure();
    Location loc = op.getLoc();
    ArrayRef<ValueRange> args = adaptor.getArgs();
    if (flatMemory) {
      if (std::optional<MemoryEffect> effect =
              memoryEffect(rewriter, loc, sorts(), op, args)) {
        effect->results.push_back({effect->memory});
        rewriter.replaceOpWithMultiple(op, std::move(effect->results));
        return success();
      }
      if (llvm::is_contained(memoryCallees, op.getCallee()))
        fallbacks.push_back(op.getCallee().str());
    }
    SmallVector<Value> operands(args.back());
    for (ValueRange arg : args.drop_back())
      operands.append(arg.begin(), arg.end());
    SmallVector<Type> domain(ValueRange(operands).getTypes());
    auto apply = [&](Type range, const std::string &name) -> Value {
      Value func = smt::DeclareFunOp::create(
          rewriter, loc, smt::SMTFuncType::get(domain, range),
          rewriter.getStringAttr(name));
      return smt::ApplyFuncOp::create(rewriter, loc, func, operands);
    };
    // The function of the next environment takes its name first, and a
    // function of a result whose name is taken gets a number appended.
    std::string envName = symbol.str() + ".env";
    llvm::StringSet<> used = {envName};
    auto unique = [&](const std::string &name) {
      std::string result = name;
      for (unsigned k = 1; !used.insert(result).second; ++k)
        result = name + "_" + std::to_string(k);
      return result;
    };
    SmallVector<SmallVector<Value>> results;
    unsigned count = op.getNumResults() - 1;
    for (auto [i, result] : llvm::enumerate(op.getResults().drop_back())) {
      std::string prefix = symbol.str();
      if (count > 1)
        prefix += "." + std::to_string(i);
      SmallVector<std::string> names;
      sortNames(result.getType(), prefix, names);
      SmallVector<Value> values;
      for (auto [sort, name] :
           llvm::zip_equal(sorts().sorts(result.getType()), names))
        values.push_back(apply(sort, unique(name)));
      MutableArrayRef<Value> rest(values);
      clampLabels(rewriter, loc, sorts(), result.getType(), rest);
      results.push_back(std::move(values));
    }
    if (flatMemory)
      results.push_back({args.back().front()});
    else
      results.push_back({apply(args.back().front().getType(), envName)});
    rewriter.replaceOpWithMultiple(op, std::move(results));
    return success();
  }
};

/// A choice becomes a declared constant for each of its sorts.
struct ArbitraryPattern : Pattern<ISA::ArbitraryOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(ISA::ArbitraryOp op, OneToNOpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    auto symbol = op->getAttrOfType<StringAttr>(symbolAttr);
    if (!symbol)
      return failure();
    Location loc = op.getLoc();
    SmallVector<std::string> names;
    sortNames(op.getType(), symbol.str(), names);
    SmallVector<Value> values;
    for (auto [sort, name] :
         llvm::zip_equal(sorts().sorts(op.getType()), names))
      values.push_back(smt::DeclareFunOp::create(rewriter, loc, sort,
                                                 rewriter.getStringAttr(name)));
    MutableArrayRef<Value> rest(values);
    clampLabels(rewriter, loc, sorts(), op.getType(), rest);
    rewriter.replaceOpWithMultiple(op, {values});
    return success();
  }
};

struct PoisonPattern : Pattern<ub::PoisonOp> {
  using Pattern::Pattern;
  LogicalResult
  matchAndRewrite(ub::PoisonOp op, OpAdaptor adaptor,
                  ConversionPatternRewriter &rewriter) const override {
    rewriter.replaceOpWithMultiple(
        op, {sorts().defaults(rewriter, op.getLoc(), op.getType())});
    return success();
  }
};

} // namespace

LogicalResult isakit::smtlib::convertFunction(func::FuncOp func,
                                              SortConverter &converter,
                                              bool flatMemory,
                                              SmallVectorImpl<std::string>
                                                  &fallbacks) {
  MLIRContext *context = func.getContext();
  ConversionTarget target(*context);
  target.addLegalDialect<smt::SMTDialect>();
  target.addDynamicallyLegalOp<func::FuncOp>([&](func::FuncOp f) {
    return converter.isSignatureLegal(f.getFunctionType()) &&
           converter.isLegal(&f.getBody());
  });
  target.addDynamicallyLegalOp<func::ReturnOp>(
      [&](func::ReturnOp op) { return converter.isLegal(op); });

  RewritePatternSet patterns(context);
  circt::populateCombToSMTConversionPatterns(converter, patterns);
  populateFunctionOpInterfaceTypeConversionPattern<func::FuncOp>(patterns,
                                                                 converter);
  populateReturnOpTypeConversionPattern(patterns, converter);
  patterns.add<DivisionPattern<comb::DivUOp, smt::BVUDivOp>,
               DivisionPattern<comb::DivSOp, smt::BVSDivOp>,
               DivisionPattern<comb::ModUOp, smt::BVURemOp>,
               DivisionPattern<comb::ModSOp, smt::BVSRemOp>,
               SelectPattern<comb::MuxOp>>(converter, context,
                                           /*benefit=*/2);
  patterns
      .add<ConstantPattern, ArithConstantPattern,
           BitwisePattern<arith::AndIOp, smt::BVAndOp>,
           BitwisePattern<arith::OrIOp, smt::BVOrOp>,
           BitwisePattern<arith::XOrIOp, smt::BVXOrOp>,
           ResizePattern<arith::ExtUIOp>, ResizePattern<arith::ExtSIOp>,
           ResizePattern<arith::TruncIOp>, ResizePattern<arith::IndexCastUIOp>,
           CmpPattern, SelectPattern<arith::SelectOp>, StructCreatePattern,
           StructExtractPattern, StructInjectPattern, StructExplodePattern,
           ArrayCreatePattern, ArrayGetPattern, ArrayInjectPattern,
           AggregateConstantPattern, EnumConstantPattern, EnumEqPattern,
           ArbitraryPattern, PoisonPattern>(converter, context);
  patterns.add<CutPattern>(converter, context, flatMemory, fallbacks);
  // The branches of the flattened control flow repeat many computations.
  PassManager simplify(context, func::FuncOp::getOperationName());
  simplify.addPass(createCanonicalizerPass());
  simplify.addPass(createCSEPass());
  if (failed(simplify.run(func)))
    return failure();
  if (failed(applyFullConversion(func.getOperation(), target,
                                 std::move(patterns))))
    return failure();
  PassManager cse(context, func::FuncOp::getOperationName());
  cse.addPass(createCSEPass());
  return cse.run(func);
}
