#include "slkit/Dialect/ECF/ECFOps.h"
#include "mlir/IR/OpImplementation.h"

using namespace slkit;
using namespace slkit::ecf;
using namespace mlir;

MutableOperandRange
ThrowOp::getMutableSuccessorOperands(RegionSuccessor successor) {
  // Forward the payload to catch regions that expect a block argument.
  if (!successor.isParent()) {
    Region *region = successor.getSuccessor();
    if (!region->empty() && region->front().getNumArguments() > 0)
      return getPayloadMutable();
  }
  // No operands forwarded to parent or the otherwise region.
  return MutableOperandRange(getOperation(), /*start=*/0, /*length=*/0);
}


ParseResult TryOp::parse(OpAsmParser &parser, OperationState &result) {
  SmallVector<Type> resultTypes;
  if (succeeded(parser.parseOptionalArrow())) {
    if (parser.parseLParen() || parser.parseTypeList(resultTypes) ||
        parser.parseRParen())
      return failure();
  }
  result.addTypes(resultTypes);

  // Parse body region.
  Region *body = result.addRegion();
  if (parser.parseRegion(*body))
    return failure();

  // Parse catch regions.
  SmallVector<Attribute> catchTypes;
  while (succeeded(parser.parseOptionalKeyword("catch"))) {
    FlatSymbolRefAttr sym;
    if (parser.parseAttribute(sym))
      return failure();
    catchTypes.push_back(sym);

    SmallVector<OpAsmParser::Argument> args;
    if (parser.parseArgumentList(args, OpAsmParser::Delimiter::Paren,
                                 /*allowType=*/true))
      return failure();

    Region *catchRegion = result.addRegion();
    if (parser.parseRegion(*catchRegion, args))
      return failure();
  }

  // Parse optional otherwise region.
  bool hasOtherwise = false;
  if (succeeded(parser.parseOptionalKeyword("otherwise"))) {
    hasOtherwise = true;
    Region *otherwiseRegion = result.addRegion();
    if (parser.parseRegion(*otherwiseRegion))
      return failure();
  }

  result.addAttribute("catch_types",
                       ArrayAttr::get(parser.getContext(), catchTypes));
  if (hasOtherwise)
    result.addAttribute("has_otherwise",
                         UnitAttr::get(parser.getContext()));

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

void TryOp::print(OpAsmPrinter &printer) {
  if (getNumResults() > 0) {
    printer << " -> (";
    llvm::interleaveComma(getResultTypes(), printer);
    printer << ')';
  }

  printer << ' ';
  printer.printRegion(getBody());

  ArrayAttr catchTypes = getCatchTypes();
  unsigned numCatch = catchTypes.size();
  for (unsigned i = 0; i < numCatch; ++i) {
    printer << " catch ";
    printer.printAttribute(catchTypes[i]);
    Region &catchRegion = getHandlers()[i];
    Block &entry = catchRegion.front();
    printer << '(';
    llvm::interleaveComma(entry.getArguments(), printer,
                          [&](BlockArgument arg) {
                            printer.printRegionArgument(arg);
                          });
    printer << ") ";
    printer.printRegion(catchRegion, /*printEntryBlockArgs=*/false);
  }

  if (getHasOtherwise()) {
    printer << " otherwise ";
    printer.printRegion(getHandlers()[numCatch]);
  }

  printer.printOptionalAttrDict(getOperation()->getAttrs(),
                                {"catch_types", "has_otherwise"});
}

LogicalResult TryOp::verify() {
  size_t numCatch = getCatchTypes().size();
  size_t expectedHandlers = numCatch + (getHasOtherwise() ? 1 : 0);

  if (getHandlers().size() != expectedHandlers)
    return emitOpError("expected ")
           << expectedHandlers << " handler regions, got "
           << getHandlers().size();

  for (auto attr : getCatchTypes()) {
    if (!mlir::isa<FlatSymbolRefAttr>(attr))
      return emitOpError("catch_types must be an array of symbol references");
  }

  for (size_t i = 0; i < numCatch; ++i) {
    Region &catchRegion = getHandlers()[i];
    if (catchRegion.empty())
      return emitOpError("catch region ") << i << " is empty";
    if (catchRegion.front().getNumArguments() != 1)
      return emitOpError("catch region ")
             << i << " must have exactly one block argument, got "
             << catchRegion.front().getNumArguments();
  }

  if (getHasOtherwise()) {
    Region &otherwise = getHandlers().back();
    if (otherwise.empty())
      return emitOpError("otherwise region is empty");
    if (otherwise.front().getNumArguments() != 0)
      return emitOpError("otherwise region must have no block arguments, got ")
             << otherwise.front().getNumArguments();
  }

  return success();
}

void TryOp::getSuccessorRegions(RegionBranchPoint point,
                                SmallVectorImpl<RegionSuccessor> &regions) {
  // From parent: always enter the body.
  if (point.isParent()) {
    regions.push_back(RegionSuccessor(&getBody()));
    return;
  }

  auto terminator = point.getTerminatorPredecessorOrNull();
  if (terminator && isa<ThrowOp>(terminator.getOperation())) {
    // A throw branches to catch/otherwise handlers.
    for (Region &handler : getHandlers())
      regions.push_back(RegionSuccessor(&handler));
    return;
  }

  // A yield (from body or any handler) branches to parent.
  regions.push_back(RegionSuccessor::parent());
}

ValueRange TryOp::getSuccessorInputs(RegionSuccessor successor) {
  if (successor.isParent())
    return getResults();
  Region *region = successor.getSuccessor();
  if (!region->empty())
    return region->front().getArguments();
  return {};
}

#define GET_OP_CLASSES
#include "slkit/Dialect/ECF/ECF.cpp.inc"
