//===- ASLOps.cpp - ASL operation implementations -------------------------===//
//
// This file implements the operations for the ASL dialect.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinAttributes.h"
#include "mlir/IR/BuiltinTypes.h"
#include "mlir/Interfaces/FunctionImplementation.h"
#include "mlir/IR/OpImplementation.h"
#include "mlir/IR/PatternMatch.h"

using namespace mlir;
using namespace aslkit::asl;

//===----------------------------------------------------------------------===//
// TableGen operation definitions
//===----------------------------------------------------------------------===//

#define GET_OP_CLASSES
#include "aslkit/Dialect/ASL/ASL.cpp.inc"

//===----------------------------------------------------------------------===//
// ConstantOp
//===----------------------------------------------------------------------===//

void ConstantOp::print(OpAsmPrinter &p) {
  p << " ";
  auto value = getValue();
  // Print integer values for bits types as unsigned.
  if (auto intAttr = dyn_cast<IntegerAttr>(value)) {
    if (isa<BitsType>(getResult().getType()))
      p << intAttr.getValue().getZExtValue();
    else
      p.printAttributeWithoutType(value);
  } else {
    p.printAttributeWithoutType(value);
  }
  p << " : ";
  p.printType(getResult().getType());
}

ParseResult ConstantOp::parse(OpAsmParser &parser, OperationState &result) {
  auto loc = parser.getCurrentLocation();

  // Try to parse an integer literal first (covers !asl.int, !asl.bits, i1).
  APInt intValue;
  auto intResult = parser.parseOptionalInteger(intValue);
  if (intResult.has_value()) {
    if (failed(*intResult))
      return failure();

    // Parse `: <type>`.
    Type type;
    if (parser.parseColonType(type))
      return failure();
    result.addTypes(type);

    // Build an IntegerAttr with a builtin integer type matching the
    // target width.  The result type is the custom ASL type.
    unsigned width;
    if (auto bitsType = dyn_cast<BitsType>(type))
      width = bitsType.getWidth();
    else if (type.isInteger(1))
      width = 1;
    else
      // !asl.int — arbitrary precision, keep whatever width the parser gave.
      width = std::max(intValue.getBitWidth(), 64u);

    if (width == 0) {
      // Zero-width bitvector constant must be zero.
      intValue = APInt::getZero(0);
    } else if (width > intValue.getBitWidth()) {
      intValue = intValue.sext(width);
    } else if (width < intValue.getBitWidth()) {
      unsigned neededBits = intValue.isNegative() ? intValue.getSignificantBits()
                                                  : intValue.getActiveBits();
      if (width < neededBits)
        return parser.emitError(loc, "constant out of range for result type ");
      intValue = intValue.trunc(width);
    }

    auto intType = parser.getBuilder().getIntegerType(width);
    auto valueAttr = parser.getBuilder().getIntegerAttr(intType, intValue);
    result.addAttribute("value", valueAttr);
    return success();
  }

  // Otherwise, try to parse a string literal (covers !asl.string, !asl.real).
  std::string strValue;
  if (succeeded(parser.parseOptionalString(&strValue))) {
    Type type;
    if (parser.parseColonType(type))
      return failure();
    result.addTypes(type);
    result.addAttribute("value",
                        parser.getBuilder().getStringAttr(strValue));
    return success();
  }

  return parser.emitError(loc, "expected integer or string constant value");
}

LogicalResult ConstantOp::verify() {
  Type resultType = getResult().getType();
  Attribute value = getValue();

  if (isa<IntType>(resultType)) {
    if (!isa<IntegerAttr>(value))
      return emitOpError("expected IntegerAttr for !asl.int result");
  } else if (auto bitsType = dyn_cast<BitsType>(resultType)) {
    auto intAttr = dyn_cast<IntegerAttr>(value);
    if (!intAttr)
      return emitOpError("expected IntegerAttr for !asl.bits result");
  } else if (isa<StringType>(resultType)) {
    if (!isa<StringAttr>(value))
      return emitOpError("expected StringAttr for !asl.string result");
  } else if (isa<RealType>(resultType)) {
    if (!isa<StringAttr>(value))
      return emitOpError("expected StringAttr for !asl.real result");
  } else if (resultType.isInteger(1)) {
    auto intAttr = dyn_cast<IntegerAttr>(value);
    if (!intAttr)
      return emitOpError("expected IntegerAttr for i1 result");
  } else {
    return emitOpError("unsupported constant result type");
  }

  return success();
}

OpFoldResult ConstantOp::fold(FoldAdaptor adaptor) { return getValue(); }

//===----------------------------------------------------------------------===//
// Mixed bitvector-integer op verifiers
//===----------------------------------------------------------------------===//

LogicalResult AddBitsIntOp::verify() {
  if (getBv().getType() != getResult().getType())
    return emitOpError("result type must match bitvector operand type");
  return success();
}

LogicalResult SubBitsIntOp::verify() {
  if (getBv().getType() != getResult().getType())
    return emitOpError("result type must match bitvector operand type");
  return success();
}

//===----------------------------------------------------------------------===//
// Shift op verifiers
//===----------------------------------------------------------------------===//

LogicalResult LSLOp::verify() {
  if (getInput().getType() != getResult().getType())
    return emitOpError("result type must match input bitvector type");
  return success();
}

LogicalResult LSROp::verify() {
  if (getInput().getType() != getResult().getType())
    return emitOpError("result type must match input bitvector type");
  return success();
}

LogicalResult ASROp::verify() {
  if (getInput().getType() != getResult().getType())
    return emitOpError("result type must match input bitvector type");
  return success();
}

LogicalResult ROROp::verify() {
  if (getInput().getType() != getResult().getType())
    return emitOpError("result type must match input bitvector type");
  return success();
}

//===----------------------------------------------------------------------===//
// Slice op verifiers
//===----------------------------------------------------------------------===//

LogicalResult SetSliceOp::verify() {
  if (getInput().getType() != getResult().getType())
    return emitOpError("result type must match input type");
  return success();
}

LogicalResult SetSliceWidthOp::verify() {
  if (getInput().getType() != getResult().getType())
    return emitOpError("result type must match input type");
  return success();
}

LogicalResult SetBitOp::verify() {
  if (getInput().getType() != getResult().getType())
    return emitOpError("result type must match input type");
  auto valType = dyn_cast<BitsType>(getValue().getType());
  if (!valType || valType.getWidth() != 1)
    return emitOpError("value must be !asl.bits<1>");
  return success();
}

//===----------------------------------------------------------------------===//
// Concat verifier
//===----------------------------------------------------------------------===//

LogicalResult ConcatOp::verify() {
  auto hiType = cast<BitsType>(getHi().getType());
  auto loType = cast<BitsType>(getLo().getType());
  auto resultType = cast<BitsType>(getResult().getType());
  if (resultType.getWidth() != hiType.getWidth() + loType.getWidth())
    return emitOpError("result width must equal sum of operand widths");
  return success();
}

//===----------------------------------------------------------------------===//
// Conversion verifiers
//===----------------------------------------------------------------------===//

LogicalResult ZeroExtendOp::verify() {
  auto inType = cast<BitsType>(getInput().getType());
  auto outType = cast<BitsType>(getResult().getType());
  if (outType.getWidth() < inType.getWidth())
    return emitOpError("result width must be >= input width for zero_extend");
  return success();
}

LogicalResult SignExtendOp::verify() {
  auto inType = cast<BitsType>(getInput().getType());
  auto outType = cast<BitsType>(getResult().getType());
  if (outType.getWidth() < inType.getWidth())
    return emitOpError("result width must be >= input width for sign_extend");
  return success();
}

LogicalResult TruncateOp::verify() {
  auto inType = cast<BitsType>(getInput().getType());
  auto outType = cast<BitsType>(getResult().getType());
  if (outType.getWidth() > inType.getWidth())
    return emitOpError("result width must be <= input width for truncate");
  return success();
}

//===----------------------------------------------------------------------===//
// Array verifiers
//===----------------------------------------------------------------------===//

LogicalResult ArraySetOp::verify() {
  if (getArray().getType() != getResult().getType())
    return emitOpError("result type must match array operand type");
  auto arrayType = cast<ArrayType>(getArray().getType());
  if (getValue().getType() != arrayType.getElementType())
    return emitOpError("value type must match array element type");
  return success();
}

LogicalResult EnumArraySetOp::verify() {
  if (getArray().getType() != getResult().getType())
    return emitOpError("result type must match array operand type");
  auto arrayType = cast<EnumArrayType>(getArray().getType());
  if (getValue().getType() != arrayType.getElementType())
    return emitOpError("value type must match array element type");
  return success();
}

//===----------------------------------------------------------------------===//
// Record op verifiers
//===----------------------------------------------------------------------===//

LogicalResult RecordCreateOp::verify() {
  auto recordType = cast<RecordType>(getResult().getType());
  if (getFields().size() != recordType.getFields().size())
    return emitOpError("field count mismatch: got ")
           << getFields().size() << " but record type has "
           << recordType.getFields().size();
  for (auto [operand, field] :
       llvm::zip(getFields(), recordType.getFields())) {
    if (operand.getType() != field.type)
      return emitOpError("field '")
             << field.name.getValue() << "' type mismatch: expected "
             << field.type << " but got " << operand.getType();
  }
  return success();
}

LogicalResult SetFieldOp::verify() {
  if (getRecord().getType() != getResult().getType())
    return emitOpError("result type must match record operand type");
  return success();
}

//===----------------------------------------------------------------------===//
// IfOp
//===----------------------------------------------------------------------===//

void IfOp::build(OpBuilder &builder, OperationState &result, Value cond,
                 bool withElseRegion) {
  result.addOperands(cond);
  Region *thenRegion = result.addRegion();
  thenRegion->emplaceBlock();
  Region *elseRegion = result.addRegion();
  if (withElseRegion)
    elseRegion->emplaceBlock();
}

void IfOp::print(OpAsmPrinter &p) {
  p << " " << getCondition();
  if (!getResults().empty()) {
    p << " -> (" << getResultTypes() << ")";
  }
  p << " ";
  p.printRegion(getThenRegion(), /*printEntryBlockArgs=*/false);
  if (hasElse()) {
    p << " else ";
    p.printRegion(getElseRegion(), /*printEntryBlockArgs=*/false);
  }
  p.printOptionalAttrDict((*this)->getAttrs());
}

ParseResult IfOp::parse(OpAsmParser &parser, OperationState &result) {
  OpAsmParser::UnresolvedOperand cond;
  Type condType = parser.getBuilder().getI1Type();
  if (parser.parseOperand(cond) ||
      parser.resolveOperand(cond, condType, result.operands))
    return failure();

  // Parse optional result types.
  if (succeeded(parser.parseOptionalArrow())) {
    SmallVector<Type> resultTypes;
    if (parser.parseLParen() || parser.parseTypeList(resultTypes) ||
        parser.parseRParen())
      return failure();
    result.addTypes(resultTypes);
  }

  // Parse 'then' region.
  Region *thenRegion = result.addRegion();
  if (parser.parseRegion(*thenRegion, /*arguments=*/{}))
    return failure();

  // Parse optional 'else' region.
  Region *elseRegion = result.addRegion();
  if (succeeded(parser.parseOptionalKeyword("else"))) {
    if (parser.parseRegion(*elseRegion, /*arguments=*/{}))
      return failure();
  }

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

LogicalResult IfOp::verify() {
  if (!getResults().empty() && !hasElse())
    return emitOpError("must have an else region when yielding values");
  return success();
}

//===----------------------------------------------------------------------===//
// CaseOp
//===----------------------------------------------------------------------===//

void CaseOp::print(OpAsmPrinter &p) {
  p << " " << getScrutinee() << " : " << getScrutinee().getType();
  if (!getResults().empty())
    p << " -> (" << getResultTypes() << ")";
  p << " ";
  p.printRegion(getBody(), /*printEntryBlockArgs=*/false);
  p.printOptionalAttrDict((*this)->getAttrs());
}

ParseResult CaseOp::parse(OpAsmParser &parser, OperationState &result) {
  OpAsmParser::UnresolvedOperand scrutinee;
  Type scrutineeType;
  if (parser.parseOperand(scrutinee) || parser.parseColonType(scrutineeType) ||
      parser.resolveOperand(scrutinee, scrutineeType, result.operands))
    return failure();

  if (succeeded(parser.parseOptionalArrow())) {
    SmallVector<Type> resultTypes;
    if (parser.parseLParen() || parser.parseTypeList(resultTypes) ||
        parser.parseRParen())
      return failure();
    result.addTypes(resultTypes);
  }

  Region *body = result.addRegion();
  if (parser.parseRegion(*body, /*arguments=*/{}))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

LogicalResult CaseOp::verify() {
  // Basic validation: body should not be empty.
  if (getBody().empty())
    return emitOpError("case body must not be empty");
  return success();
}

//===----------------------------------------------------------------------===//
// WhenOp
//===----------------------------------------------------------------------===//

void WhenOp::print(OpAsmPrinter &p) {
  p << " " << getPatterns() << " ";
  p.printRegion(getBody(), /*printEntryBlockArgs=*/false);
  p.printOptionalAttrDict((*this)->getAttrs(), {"patterns"});
}

ParseResult WhenOp::parse(OpAsmParser &parser, OperationState &result) {
  ArrayAttr patterns;
  if (parser.parseAttribute(patterns))
    return failure();
  result.addAttribute("patterns", patterns);

  Region *body = result.addRegion();
  if (parser.parseRegion(*body, /*arguments=*/{}))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

//===----------------------------------------------------------------------===//
// ForOp
//===----------------------------------------------------------------------===//

void ForOp::print(OpAsmPrinter &p) {
  p << " " << getInductionVar() << " = " << getLowerBound();
  if (getDownward())
    p << " downto ";
  else
    p << " to ";
  p << getUpperBound();

  if (!getIterArgs().empty()) {
    p << " iter_args(";
    llvm::interleaveComma(
        llvm::zip(getRegionIterArgs(), getIterArgs()), p,
        [&](auto pair) {
          p << std::get<0>(pair) << " = " << std::get<1>(pair);
        });
    p << ")";
  }

  if (!getResults().empty())
    p << " -> (" << getResultTypes() << ")";

  if (auto limit = getLooplimit())
    p << " looplimit " << *limit;

  p << " ";
  p.printRegion(getBody(), /*printEntryBlockArgs=*/false);
  p.printOptionalAttrDict((*this)->getAttrs(),
                          {"downward", "looplimit"});
}

ParseResult ForOp::parse(OpAsmParser &parser, OperationState &result) {
  auto &builder = parser.getBuilder();
  Type intType = IntType::get(builder.getContext());

  // Parse induction variable.
  OpAsmParser::Argument inductionVar;
  inductionVar.type = intType;

  OpAsmParser::UnresolvedOperand lowerBound, upperBound;
  if (parser.parseArgument(inductionVar) || parser.parseEqual() ||
      parser.parseOperand(lowerBound))
    return failure();

  // Parse direction.
  bool downward = false;
  if (succeeded(parser.parseOptionalKeyword("downto")))
    downward = true;
  else if (parser.parseKeyword("to"))
    return failure();

  if (downward)
    result.addAttribute("downward", builder.getUnitAttr());

  if (parser.parseOperand(upperBound) ||
      parser.resolveOperand(lowerBound, intType, result.operands) ||
      parser.resolveOperand(upperBound, intType, result.operands))
    return failure();

  // Parse optional iter_args.
  SmallVector<OpAsmParser::Argument> regionArgs;
  SmallVector<OpAsmParser::UnresolvedOperand> iterOperands;
  regionArgs.push_back(inductionVar);

  if (succeeded(parser.parseOptionalKeyword("iter_args"))) {
    if (parser.parseLParen())
      return failure();
    do {
      OpAsmParser::Argument arg;
      OpAsmParser::UnresolvedOperand operand;
      if (parser.parseArgument(arg) || parser.parseEqual() ||
          parser.parseOperand(operand))
        return failure();
      regionArgs.push_back(arg);
      iterOperands.push_back(operand);
    } while (succeeded(parser.parseOptionalComma()));
    if (parser.parseRParen())
      return failure();
  }

  // Parse optional result types.
  SmallVector<Type> resultTypes;
  if (succeeded(parser.parseOptionalArrow())) {
    if (parser.parseLParen() || parser.parseTypeList(resultTypes) ||
        parser.parseRParen())
      return failure();
    result.addTypes(resultTypes);
  }

  // Resolve iter_args operand types from result types.
  for (size_t i = 0; i < iterOperands.size(); ++i) {
    Type type = i < resultTypes.size() ? resultTypes[i] : intType;
    regionArgs[i + 1].type = type;
    if (parser.resolveOperand(iterOperands[i], type, result.operands))
      return failure();
  }

  // Parse optional looplimit.
  if (succeeded(parser.parseOptionalKeyword("looplimit"))) {
    int64_t limit;
    if (parser.parseInteger(limit))
      return failure();
    result.addAttribute("looplimit", builder.getI64IntegerAttr(limit));
  }

  // Parse body region.
  Region *body = result.addRegion();
  if (parser.parseRegion(*body, regionArgs))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

LogicalResult ForOp::verify() {
  if (getBody().getNumArguments() !=
      static_cast<unsigned>(1 + getIterArgs().size()))
    return emitOpError("body block argument count mismatch");
  return success();
}

//===----------------------------------------------------------------------===//
// WhileOp
//===----------------------------------------------------------------------===//

void WhileOp::print(OpAsmPrinter &p) {
  if (!getIterArgs().empty()) {
    p << " iter_args(";
    llvm::interleaveComma(getIterArgs(), p,
                          [&](Value v) { p << v << " : " << v.getType(); });
    p << ")";
  }

  if (!getResults().empty())
    p << " -> (" << getResultTypes() << ")";

  if (auto limit = getLooplimit())
    p << " looplimit " << *limit;

  p << " ";
  p.printRegion(getCondRegion(), /*printEntryBlockArgs=*/true);
  p << " do ";
  p.printRegion(getBodyRegion(), /*printEntryBlockArgs=*/true);
  p.printOptionalAttrDict((*this)->getAttrs(), {"looplimit"});
}

ParseResult WhileOp::parse(OpAsmParser &parser, OperationState &result) {
  auto &builder = parser.getBuilder();

  SmallVector<OpAsmParser::UnresolvedOperand> iterOperands;
  SmallVector<Type> iterTypes;

  if (succeeded(parser.parseOptionalKeyword("iter_args"))) {
    if (parser.parseLParen())
      return failure();
    do {
      OpAsmParser::UnresolvedOperand operand;
      Type type;
      if (parser.parseOperand(operand) || parser.parseColonType(type))
        return failure();
      iterOperands.push_back(operand);
      iterTypes.push_back(type);
    } while (succeeded(parser.parseOptionalComma()));
    if (parser.parseRParen())
      return failure();
  }

  for (size_t i = 0; i < iterOperands.size(); ++i) {
    if (parser.resolveOperand(iterOperands[i], iterTypes[i], result.operands))
      return failure();
  }

  if (succeeded(parser.parseOptionalArrow())) {
    SmallVector<Type> resultTypes;
    if (parser.parseLParen() || parser.parseTypeList(resultTypes) ||
        parser.parseRParen())
      return failure();
    result.addTypes(resultTypes);
  }

  if (succeeded(parser.parseOptionalKeyword("looplimit"))) {
    int64_t limit;
    if (parser.parseInteger(limit))
      return failure();
    result.addAttribute("looplimit", builder.getI64IntegerAttr(limit));
  }

  Region *condRegion = result.addRegion();
  if (parser.parseRegion(*condRegion))
    return failure();

  if (parser.parseKeyword("do"))
    return failure();

  Region *bodyRegion = result.addRegion();
  if (parser.parseRegion(*bodyRegion))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

LogicalResult WhileOp::verify() { return success(); }

//===----------------------------------------------------------------------===//
// RepeatOp
//===----------------------------------------------------------------------===//

void RepeatOp::print(OpAsmPrinter &p) {
  if (auto limit = getLooplimit())
    p << " looplimit " << *limit;
  p << " ";
  p.printRegion(getBody(), /*printEntryBlockArgs=*/false);
  p.printOptionalAttrDict((*this)->getAttrs(), {"looplimit"});
}

ParseResult RepeatOp::parse(OpAsmParser &parser, OperationState &result) {
  auto &builder = parser.getBuilder();

  if (succeeded(parser.parseOptionalKeyword("looplimit"))) {
    int64_t limit;
    if (parser.parseInteger(limit))
      return failure();
    result.addAttribute("looplimit", builder.getI64IntegerAttr(limit));
  }

  Region *body = result.addRegion();
  if (parser.parseRegion(*body, /*arguments=*/{}))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

LogicalResult RepeatOp::verify() { return success(); }

//===----------------------------------------------------------------------===//
// FuncOp
//===----------------------------------------------------------------------===//

void FuncOp::build(OpBuilder &builder, OperationState &result, StringRef name,
                   FunctionType type, ArrayRef<NamedAttribute> attrs,
                   ArrayRef<DictionaryAttr> argAttrs) {
  result.addAttribute(SymbolTable::getSymbolAttrName(),
                      builder.getStringAttr(name));
  result.addAttribute(getFunctionTypeAttrName(result.name),
                      TypeAttr::get(type));
  result.attributes.append(attrs.begin(), attrs.end());
  result.addRegion();

  if (argAttrs.empty())
    return;
  assert(type.getNumInputs() == argAttrs.size());
  call_interface_impl::addArgAndResultAttrs(
      builder, result, argAttrs, /*resultAttrs=*/{},
      getArgAttrsAttrName(result.name), getResAttrsAttrName(result.name));
}

void FuncOp::print(OpAsmPrinter &p) {
  function_interface_impl::printFunctionOp(
      p, *this, /*isVariadic=*/false,
      getFunctionTypeAttrName(), getArgAttrsAttrName(), getResAttrsAttrName());
  // Print extra attributes.
  SmallVector<StringRef> elided = {
      SymbolTable::getSymbolAttrName(), getFunctionTypeAttrName(),
      getArgAttrsAttrName(), getResAttrsAttrName()};
  SmallVector<NamedAttribute> extraAttrs;
  for (auto &attr : (*this)->getAttrs()) {
    if (llvm::is_contained(elided, attr.getName()))
      continue;
    extraAttrs.push_back(attr);
  }
  if (!extraAttrs.empty()) {
    p << " attributes ";
    p.printOptionalAttrDict(extraAttrs);
  }
}

ParseResult FuncOp::parse(OpAsmParser &parser, OperationState &result) {
  auto buildFuncType =
      [](Builder &builder, ArrayRef<Type> argTypes, ArrayRef<Type> results,
         function_interface_impl::VariadicFlag,
         std::string &) { return builder.getFunctionType(argTypes, results); };

  return function_interface_impl::parseFunctionOp(
      parser, result, /*allowVariadic=*/false,
      getFunctionTypeAttrName(result.name), buildFuncType,
      getArgAttrsAttrName(result.name), getResAttrsAttrName(result.name));
}

//===----------------------------------------------------------------------===//
// WriteRegOp
//===----------------------------------------------------------------------===//

void WriteRegOp::print(OpAsmPrinter &p) {
  p << " " << getRegName() << "(";
  llvm::interleaveComma(getIndices(), p);
  p << "), " << getValue();
  p.printOptionalAttrDict((*this)->getAttrs(), {"reg_name"});
  p << " : (";
  llvm::interleaveComma(getIndices().getTypes(), p);
  p << "), " << getValue().getType();
}

ParseResult WriteRegOp::parse(OpAsmParser &parser, OperationState &result) {
  StringAttr regName;
  if (parser.parseAttribute(regName))
    return failure();
  result.addAttribute("reg_name", regName);

  SmallVector<OpAsmParser::UnresolvedOperand> indices;
  if (parser.parseLParen() ||
      parser.parseOperandList(indices) ||
      parser.parseRParen() || parser.parseComma())
    return failure();

  OpAsmParser::UnresolvedOperand value;
  if (parser.parseOperand(value))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  // Parse types: (index_types), value_type
  SmallVector<Type> indexTypes;
  Type valueType;
  if (parser.parseColon() || parser.parseLParen() ||
      parser.parseTypeList(indexTypes) || parser.parseRParen() ||
      parser.parseComma() || parser.parseType(valueType))
    return failure();

  if (parser.resolveOperands(indices, indexTypes, parser.getCurrentLocation(),
                             result.operands) ||
      parser.resolveOperand(value, valueType, result.operands))
    return failure();

  return success();
}

//===----------------------------------------------------------------------===//
// RecordCreateOp
//===----------------------------------------------------------------------===//

void RecordCreateOp::print(OpAsmPrinter &p) {
  p << " " << getRecordName() << " {";
  auto recordType = cast<RecordType>(getResult().getType());
  llvm::interleaveComma(
      llvm::zip(recordType.getFields(), getFields()), p,
      [&](auto pair) {
        p << std::get<0>(pair).name.getValue() << " = " << std::get<1>(pair);
      });
  p << "}";
  p.printOptionalAttrDict((*this)->getAttrs(), {"record_name"});
  p << " : " << getResult().getType();
}

ParseResult RecordCreateOp::parse(OpAsmParser &parser,
                                  OperationState &result) {
  StringAttr recordName;
  if (parser.parseAttribute(recordName))
    return failure();
  result.addAttribute("record_name", recordName);

  if (parser.parseLBrace())
    return failure();

  SmallVector<OpAsmParser::UnresolvedOperand> fieldOperands;
  if (parser.parseOptionalRBrace()) {
    do {
      std::string fieldName;
      OpAsmParser::UnresolvedOperand operand;
      if (parser.parseKeywordOrString(&fieldName) || parser.parseEqual() ||
          parser.parseOperand(operand))
        return failure();
      fieldOperands.push_back(operand);
    } while (succeeded(parser.parseOptionalComma()));
    if (parser.parseRBrace())
      return failure();
  }

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  Type resultType;
  if (parser.parseColonType(resultType))
    return failure();
  result.addTypes(resultType);

  auto recordType = dyn_cast<RecordType>(resultType);
  if (!recordType)
    return parser.emitError(parser.getCurrentLocation(),
                            "expected record type");

  for (size_t i = 0; i < fieldOperands.size(); ++i) {
    Type fieldType = i < recordType.getFields().size()
                         ? recordType.getFields()[i].type
                         : Type();
    if (!fieldType)
      return parser.emitError(parser.getCurrentLocation(),
                              "too many field operands");
    if (parser.resolveOperand(fieldOperands[i], fieldType, result.operands))
      return failure();
  }

  return success();
}

//===----------------------------------------------------------------------===//
// ExceptionOp
//===----------------------------------------------------------------------===//

void ExceptionOp::print(OpAsmPrinter &p) {
  p << " " << getExceptionName() << " {";
  auto excType = cast<ExceptionType>(getResult().getType());
  llvm::interleaveComma(
      llvm::zip(excType.getFields(), getFields()), p,
      [&](auto pair) {
        p << std::get<0>(pair).name.getValue() << " = " << std::get<1>(pair);
      });
  p << "}";
  p.printOptionalAttrDict((*this)->getAttrs(), {"exception_name"});
  p << " : " << getResult().getType();
}

ParseResult ExceptionOp::parse(OpAsmParser &parser, OperationState &result) {
  StringAttr excName;
  if (parser.parseAttribute(excName))
    return failure();
  result.addAttribute("exception_name", excName);

  if (parser.parseLBrace())
    return failure();

  SmallVector<OpAsmParser::UnresolvedOperand> fieldOperands;
  if (parser.parseOptionalRBrace()) {
    do {
      std::string fieldName;
      OpAsmParser::UnresolvedOperand operand;
      if (parser.parseKeywordOrString(&fieldName) || parser.parseEqual() ||
          parser.parseOperand(operand))
        return failure();
      fieldOperands.push_back(operand);
    } while (succeeded(parser.parseOptionalComma()));
    if (parser.parseRBrace())
      return failure();
  }

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  Type resultType;
  if (parser.parseColonType(resultType))
    return failure();
  result.addTypes(resultType);

  auto excType = dyn_cast<ExceptionType>(resultType);
  if (!excType)
    return parser.emitError(parser.getCurrentLocation(),
                            "expected exception type");

  for (size_t i = 0; i < fieldOperands.size(); ++i) {
    Type fieldType = i < excType.getFields().size()
                         ? excType.getFields()[i].type
                         : Type();
    if (!fieldType)
      return parser.emitError(parser.getCurrentLocation(),
                              "too many field operands");
    if (parser.resolveOperand(fieldOperands[i], fieldType, result.operands))
      return failure();
  }

  return success();
}

//===----------------------------------------------------------------------===//
// TryOp
//===----------------------------------------------------------------------===//

void TryOp::print(OpAsmPrinter &p) {
  if (!getResults().empty())
    p << " -> (" << getResultTypes() << ")";
  p << " ";
  p.printRegion(getTryBody(), /*printEntryBlockArgs=*/false);
  for (auto &catchRegion : getCatchRegions()) {
    p << " catch ";
    p.printRegion(catchRegion, /*printEntryBlockArgs=*/true);
  }
  p.printOptionalAttrDict((*this)->getAttrs());
}

ParseResult TryOp::parse(OpAsmParser &parser, OperationState &result) {
  if (succeeded(parser.parseOptionalArrow())) {
    SmallVector<Type> resultTypes;
    if (parser.parseLParen() || parser.parseTypeList(resultTypes) ||
        parser.parseRParen())
      return failure();
    result.addTypes(resultTypes);
  }

  // Parse try body.
  Region *tryBody = result.addRegion();
  if (parser.parseRegion(*tryBody, /*arguments=*/{}))
    return failure();

  // Parse catch regions.
  while (succeeded(parser.parseOptionalKeyword("catch"))) {
    Region *catchRegion = result.addRegion();
    if (parser.parseRegion(*catchRegion))
      return failure();
  }

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

LogicalResult TryOp::verify() {
  if (getTryBody().empty())
    return emitOpError("try body must not be empty");
  return success();
}

//===----------------------------------------------------------------------===//
// CallOp
//===----------------------------------------------------------------------===//

LogicalResult
CallOp::verifySymbolUses(SymbolTableCollection &symbolTable) {
  // Verify that the callee attribute refers to a valid ASL function.
  auto fnAttr = (*this)->getAttrOfType<FlatSymbolRefAttr>("callee");
  if (!fnAttr)
    return emitOpError("requires a 'callee' symbol reference attribute");

  auto fn =
      symbolTable.lookupNearestSymbolFrom<FuncOp>(*this, fnAttr.getAttr());
  if (!fn)
    return emitOpError() << "'" << fnAttr.getValue()
                         << "' does not reference a valid function";

  return success();
}

//===----------------------------------------------------------------------===//
// State access memory effects
//===----------------------------------------------------------------------===//

void ReadRegOp::getEffects(
    SmallVectorImpl<SideEffects::EffectInstance<MemoryEffects::Effect>>
        &effects) {
  effects.emplace_back(MemoryEffects::Read::get());
}

void WriteRegOp::getEffects(
    SmallVectorImpl<SideEffects::EffectInstance<MemoryEffects::Effect>>
        &effects) {
  effects.emplace_back(MemoryEffects::Write::get());
}

void ReadMemOp::getEffects(
    SmallVectorImpl<SideEffects::EffectInstance<MemoryEffects::Effect>>
        &effects) {
  effects.emplace_back(MemoryEffects::Read::get());
}

void WriteMemOp::getEffects(
    SmallVectorImpl<SideEffects::EffectInstance<MemoryEffects::Effect>>
        &effects) {
  effects.emplace_back(MemoryEffects::Write::get());
}

void ReadGlobalOp::getEffects(
    SmallVectorImpl<SideEffects::EffectInstance<MemoryEffects::Effect>>
        &effects) {
  effects.emplace_back(MemoryEffects::Read::get());
}

void WriteGlobalOp::getEffects(
    SmallVectorImpl<SideEffects::EffectInstance<MemoryEffects::Effect>>
        &effects) {
  effects.emplace_back(MemoryEffects::Write::get());
}
