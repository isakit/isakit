#include "slkit/Dialect/ASL/ASLOps.h"
#include "mlir/IR/OpImplementation.h"

using namespace slkit;
using namespace slkit::asl;
using namespace mlir;

// ReadOp

LogicalResult ReadOp::verify() {
  auto refType = mlir::cast<RefType>(getRef().getType());
  if (refType.getInner() != getResult().getType())
    return emitOpError("result type ")
           << getResult().getType() << " must match ref inner type "
           << refType.getInner();
  return success();
}

// FuncOp

ParseResult FuncOp::parse(OpAsmParser &parser, OperationState &result) {
  StringAttr nameAttr;
  if (parser.parseSymbolName(nameAttr, "sym_name", result.attributes))
    return failure();

  SmallVector<OpAsmParser::Argument> args;
  if (parser.parseArgumentList(args, OpAsmParser::Delimiter::Paren,
                               /*allowType=*/true))
    return failure();

  SmallVector<Type> resultTypes;
  if (succeeded(parser.parseOptionalArrow())) {
    Type returnType;
    if (parser.parseType(returnType))
      return failure();
    resultTypes.push_back(returnType);
  }

  SmallVector<Type> argTypes;
  for (auto &arg : args)
    argTypes.push_back(arg.type);
  auto funcType = FunctionType::get(parser.getContext(), argTypes, resultTypes);
  result.addAttribute("function_type", TypeAttr::get(funcType));

  if (parser.parseOptionalAttrDictWithKeyword(result.attributes))
    return failure();

  if (!result.attributes.get("params_count"))
    result.addAttribute("params_count",
                        parser.getBuilder().getI64IntegerAttr(0));

  Region *body = result.addRegion();
  if (parser.parseRegion(*body, args))
    return failure();

  return success();
}

void FuncOp::print(OpAsmPrinter &printer) {
  printer << ' ';
  printer.printSymbolName(getSymName());

  auto funcType = getFunctionType();
  printer << '(';
  if (!getBody().empty()) {
    Block &entryBlock = getBody().front();
    for (unsigned i = 0; i < funcType.getNumInputs(); ++i) {
      if (i > 0)
        printer << ", ";
      printer.printRegionArgument(entryBlock.getArgument(i));
    }
  }
  printer << ')';

  if (funcType.getNumResults() > 0) {
    printer << " -> ";
    if (funcType.getNumResults() == 1)
      printer << funcType.getResult(0);
    else {
      printer << '(';
      llvm::interleaveComma(funcType.getResults(), printer);
      printer << ')';
    }
  }

  printer.printOptionalAttrDictWithKeyword(getOperation()->getAttrs(),
                                           {"sym_name", "function_type"});

  if (!getBody().empty()) {
    printer << ' ';
    printer.printRegion(getBody(), /*printEntryBlockArgs=*/false);
  }
}

// ForOp

ParseResult ForOp::parse(OpAsmParser &parser, OperationState &result) {
  StringAttr indexName;
  OpAsmParser::UnresolvedOperand startOp, endOp;

  if (parser.parseAttribute(indexName, "index_name", result.attributes) ||
      parser.parseEqual() || parser.parseOperand(startOp))
    return failure();

  // Parse direction keyword.
  StringRef dirKeyword;
  if (parser.parseKeyword(&dirKeyword))
    return failure();
  if (dirKeyword == "to")
    result.addAttribute("dir", ForDirectionAttr::get(parser.getContext(),
                                                     ForDirection::Up));
  else if (dirKeyword == "downto")
    result.addAttribute("dir", ForDirectionAttr::get(parser.getContext(),
                                                     ForDirection::Down));
  else
    return parser.emitError(parser.getCurrentLocation(),
                            "expected 'to' or 'downto'");

  if (parser.parseOperand(endOp))
    return failure();

  Type indexType;
  if (parser.parseColon() || parser.parseType(indexType))
    return failure();

  if (parser.resolveOperand(startOp, indexType, result.operands) ||
      parser.resolveOperand(endOp, indexType, result.operands))
    return failure();

  Region *body = result.addRegion();
  if (parser.parseRegion(*body))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

void ForOp::print(OpAsmPrinter &printer) {
  printer << ' ';
  printer.printAttribute(getIndexNameAttr());
  printer << " = " << getStart();

  if (getDir() == ForDirection::Up)
    printer << " to ";
  else
    printer << " downto ";

  printer << getEnd();
  printer << " : " << getStart().getType() << ' ';
  printer.printRegion(getBody());
  printer.printOptionalAttrDict(getOperation()->getAttrs(),
                                {"index_name", "dir"});
}

// TryOp

ParseResult TryOp::parse(OpAsmParser &parser, OperationState &result) {
  Region *body = result.addRegion();
  if (parser.parseRegion(*body))
    return failure();

  SmallVector<Attribute> catchNames;
  SmallVector<Attribute> catchTypes;
  while (succeeded(parser.parseOptionalKeyword("catch"))) {
    StringAttr name;
    if (parser.parseAttribute(name))
      return failure();
    catchNames.push_back(name);

    Type ty;
    if (parser.parseColon() || parser.parseType(ty))
      return failure();
    catchTypes.push_back(TypeAttr::get(ty));

    Region *catchRegion = result.addRegion();
    if (parser.parseRegion(*catchRegion))
      return failure();
  }

  bool hasOtherwise = false;
  if (succeeded(parser.parseOptionalKeyword("otherwise"))) {
    hasOtherwise = true;
    Region *otherwiseRegion = result.addRegion();
    if (parser.parseRegion(*otherwiseRegion))
      return failure();
  }

  result.addAttribute("catch_names",
                       ArrayAttr::get(parser.getContext(), catchNames));
  result.addAttribute("catch_types",
                       ArrayAttr::get(parser.getContext(), catchTypes));
  if (hasOtherwise)
    result.addAttribute("has_otherwise", UnitAttr::get(parser.getContext()));

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

void TryOp::print(OpAsmPrinter &printer) {
  printer << ' ';
  printer.printRegion(getBody());

  ArrayAttr catchNames = getCatchNames();
  ArrayAttr catchTypes = getCatchTypes();
  for (unsigned i = 0; i < catchNames.size(); ++i) {
    printer << " catch " << catchNames[i] << " : "
            << mlir::cast<TypeAttr>(catchTypes[i]).getValue() << ' ';
    printer.printRegion(getHandlers()[i]);
  }

  if (getHasOtherwise()) {
    printer << " otherwise ";
    printer.printRegion(getHandlers()[catchNames.size()]);
  }

  printer.printOptionalAttrDict(getOperation()->getAttrs(),
                                {"catch_names", "catch_types",
                                 "has_otherwise"});
}

LogicalResult TryOp::verify() {
  size_t numCatch = getCatchNames().size();
  if (numCatch != getCatchTypes().size())
    return emitOpError("mismatched catch_names and catch_types sizes");

  size_t expectedHandlers = numCatch + (getHasOtherwise() ? 1 : 0);
  if (getHandlers().size() != expectedHandlers)
    return emitOpError("expected ")
           << expectedHandlers << " handler regions, got "
           << getHandlers().size();

  return success();
}

#define GET_OP_CLASSES
#include "slkit/Dialect/ASL/ASL.cpp.inc"
